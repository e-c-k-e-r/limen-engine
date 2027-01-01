#include <limen/engine/save/save.h>
#include <limen/utils/math/transform.h>
#include <limen/engine/io/io.h>
#include <limen/engine/game/game.h>
#include <limen/engine/record/entity.h>
#include <limen/engine/record/archive.h>
#include <limen/engine/inventory/inventory.h>
#include <limen/engine/scene/scene.h>
#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/spawn.h>
#include <limen/engine/description/description.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/property/property.h>
#include <limen/engine/asset/pack.h>
#include <limen/engine/gui/gui.h>
#include <limen/utils/renderer/backend.h>
#include <limen/utils/image/image.h>
#include <limen/utils/hook/hook.h>
#include <limen/utils/hook/payloads.h>
#include <limen/utils/io/console.h>
#include <limen/utils/io/vfs.h>
#include <limen/utils/io/file.h>
#include <limen/utils/io/fmt.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/time/time.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/init/init.h>
#include "../region/world/behavior.h"

#include <algorithm>
#include <optional>
#include <atomic>
#include <ctime>

const limen::property::Table& pod::Save::properties() {
	using Self = pod::Save;
	static const auto table = limen::property::table<Self>( "save", {
		LIMEN_PROPERTY( file, "file", "its file" ),
		LIMEN_PROPERTY( name, "name", "what it is of: a map's name, or the scene's game's" ),
		LIMEN_PROPERTY( scene, "scene", "the scene it loads" ),
		LIMEN_PROPERTY( map, "map", "and that scene's map" ),
		LIMEN_PROPERTY( icon, "icon", "its picture: the frame at save time" ),
		LIMEN_PROPERTY( time, "time", "when, seconds since 1970" ),
		LIMEN_PROPERTY( date, "date", "when, local time" ),
	} );
	return table;
}
const limen::property::Table& pod::SaveReport::properties() {
	using Self = pod::SaveReport;
	static const auto table = limen::property::table<Self>( "save report", {
		LIMEN_PROPERTY( save.file, "save.file", "its file; none: not written" ),
		LIMEN_PROPERTY( save.name, "save.name", "what it is of" ),
		LIMEN_PROPERTY( save.scene, "save.scene", "the scene it loads" ),
		LIMEN_PROPERTY( save.map, "save.map", "and that scene's map" ),
		LIMEN_PROPERTY( save.icon, "save.icon", "its picture" ),
		LIMEN_PROPERTY( save.time, "save.time", "when, seconds since 1970" ),
		LIMEN_PROPERTY( save.date, "save.date", "when, local time" ),
		LIMEN_PROPERTY( why, "why", "why it was not written" ),
		LIMEN_PROPERTY( records, "records", "how many records it holds" ),
		LIMEN_PROPERTY( spawned, "spawned", "how many spawned entities it makes again" ),
		LIMEN_PROPERTY( unsaid, "unsaid", "how many entities hold what a record cannot say, left as the scene loads them, or cannot be made again" ),
		LIMEN_PROPERTY( reasons, "reasons", "those, their names by why" ),
	} );
	return table;
}

namespace {
	double arrivedAt = -1.0; // (limen::save::arrived)
	size_t travelledTo = 0; // (limen::save::travelled)
}
namespace {
	constexpr uint32_t ICON_WIDTH = 320; // at most, halved down to it
	constexpr double SCRIPTS_GRACE = 3.0; // seconds an entity's scripts have to say what they hold before its record is given as it is
	constexpr double LOADS_GRACE = 10.0; // its assets have to come in
	constexpr double REFERENCES_GRACE = 10.0; // and what its record refers to has to come in, else those references are none
	constexpr uint8_t SPAWNED = 1; // the spawned list's version
	constexpr double HOLD_MOST = 10.0; // seconds a load covers its scene at most once it is in (what is not given by then is given seen)
	constexpr double ASKED_MOST = 60.0; // and for its scene to come in at all

	// a load's records waiting for their entities, and the spawns to make again
	struct Pending {
		bool active = false;
		limen::stl::string file, scene, map;
		size_t from = 0; // the scene current when it was asked: the load's comes after
		limen::stl::vector<limen::description::Spawn> spawns;
		limen::stl::vector<limen::record::Entry> entries;
		limen::stl::vector<uint8_t> player;
		bool playerGiven = false;
		// a level change's: the landmark it is put by, and where it was from it (Source's landmarks do not turn: as the world's axes)
		limen::stl::string landmark, landmarkKind; // (of those named so, the one of this class: Source's info_landmark)
		pod::Vector3f offset = {};
		bool travels = false, placed = false;
		// and what the player holds, made again in the new map: what it is made from, its record, its ID in the map it was in (the player's record
		// refers to it by that: to the new one's as it is made), as Source carries the player's weapons through a level change
		struct Carried { limen::description::Spawn spawn; limen::stl::vector<uint8_t> record; limen::stl::string id, name; };
		limen::stl::vector<Carried> carried;
		limen::stl::unordered_set<limen::stl::string> carrying; // their IDs in the new map while their records wait: the player's waits for them
		double asked = -1, started = -1, spawned = -1, checked = -1;
		limen::stl::unordered_map<size_t, double> found; // an entity's uid: when it was first found
		size_t given = 0, kept = 0, made = 0, unmade = 0;
	} pending;

	// what each spawn is made from and under, as a save keeps them
	limen::stl::vector<uint8_t> bytesOf( const limen::stl::vector<limen::description::Spawn>& spawns ) {
		limen::record::Writer out;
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
	bool spawnsOf( const limen::stl::vector<uint8_t>& bytes, limen::stl::vector<limen::description::Spawn>& out ) {
		limen::record::Reader in( bytes );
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
	limen::stl::string last; // what the last load gave

	// a load not given yet: its scene covered (as the load is not seen, nor played through), the player held (the player's input reads it on
	// its own thread)
	std::atomic<bool> held{ false };
	void cover() {
		if ( !::held ) return;
		const auto size = limen::gui::screen();
		limen::gui::rect( { 0, 0, size.x, size.y }, { 0, 0, 0, 1 } );
		const limen::stl::string text = "Loading";
		const auto measured = limen::gui::measure( text );
		limen::gui::text( { ( size.x - measured.x ) * 0.5f, ( size.y - measured.y ) * 0.5f }, text );
	}

	// the pose its description layers place it at, which a record is taken against
	pod::Transform<> placedAt( limen::Object& entity ) {
		const auto* origin = limen::description::originOf( entity );
		return origin ? limen::description::placed( origin->layers() ) : pod::Transform<>{};
	}
	// the root whose nodes the scene's regions hold records of (taken away with their region), NULL if none
	limen::Object* regionsOf( limen::Object& scene ) {
		return scene.hasComponent<limen::WorldRegionBehavior::State>() ? limen::WorldRegionBehavior::rootOf( scene ) : NULL;
	}
	// what its records belong to: what loading it loads
	limen::stl::string scopeOf( const limen::stl::string& scene, const limen::stl::string& map ) { return map.empty() ? scene : scene + " " + map; }
	// what a save is of: its map's name, else the game its own file names, else the scene's name
	limen::stl::string nameOf( limen::Scene& scene, const limen::SceneBehavior::State& loaded ) {
		if ( !loaded.map.empty() ) return limen::io::basename( loaded.map );
		pod::Playable playable;
		const auto* origin = limen::description::originOf( scene );
		if ( origin && origin->description && limen::description::load( { origin->description }, pod::Playable::properties(), &playable ) > 0 && !playable.name.empty() ) return playable.name;
		return loaded.name;
	}
	// a file name of it: letters, digits, `.` and `-`
	limen::stl::string fileNameOf( limen::stl::string text ) {
		for ( auto& c : text ) if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '.' || c == '-' ) ) c = '_';
		return text;
	}
	limen::stl::string dateOf( uint64_t time ) { return time ? limen::string::time( "%Y-%m-%d %H:%M", (std::time_t) time ) : limen::stl::string(); }
	// the scene's frame as it is drawn, scaled down, as a PNG; empty when nothing is drawn
	limen::stl::vector<uint8_t> iconOf() {
		pod::Image shot = limen::renderer::screenshot( limen::renderer::Capture::SCENE );
		if ( shot.pixels.empty() || shot.channels == 0 || shot.bpp != shot.channels * 8 ) return {};
		while ( shot.size.x > ICON_WIDTH ) shot = limen::image::halve( shot );
		if ( shot.channels == 4 ) for ( size_t i = 3; i < shot.pixels.size(); i += 4 ) shot.pixels[i] = 255; // (what the scene's target leaves clear is not see-through)
		limen::stl::vector<uint8_t> png;
		limen::image::save( shot, png, false, "png" );
		return png;
	}

	// the records of the scene's entities, by persistent ID: each one that differs from how it was placed, an instance's nodes the game removed, and
	// the placed entities it removed; what each spawn is made from and under, with its record; not the player's
	struct Gathered {
		limen::stl::vector<limen::record::Entry> entries;
		limen::stl::vector<limen::description::Spawn> spawns;
		size_t unsaid = 0;
		limen::stl::map<limen::stl::string, limen::stl::vector<limen::stl::string>> reasons;
	};
	void gather( limen::Scene& scene, Gathered& out ) {
		auto* regions = ::regionsOf( scene );
		limen::stl::unordered_set<limen::stl::string> seen;
		limen::stl::unordered_set<const limen::Entity*> unmakeable; // spawns a load cannot make again
		const auto take = [&]( const limen::stl::string& id, const limen::stl::string& name, limen::record::Capture&& capture ) {
			if ( capture.kind == limen::record::Kind::COMPLEX ) { ++out.unsaid; out.reasons[capture.why].emplace_back( name ); return; }
			if ( capture.kind == limen::record::Kind::PRISTINE ) return;
			out.entries.emplace_back( limen::record::Entry{ id, name, std::move( capture.bytes ) } );
		};
		const auto underUnmakeable = [&]( const limen::Entity& entity ) {
			if ( unmakeable.empty() ) return false;
			for ( const limen::Entity* at = entity.hasParent() ? &entity.getParent() : nullptr; at; at = at->hasParent() ? &at->getParent() : nullptr ) if ( unmakeable.count( at ) ) return true;
			return false;
		};
		limen::stl::vector<limen::Object*> roots;
		scene.process( [&]( limen::Entity* each ) {
			auto& entity = each->as<limen::Object>();
			const bool instance = limen::graph::instanceOf( std::as_const( entity ) ) != NULL;
			// the scene: what of its tables changed (its behaviors hold what a record cannot)
			if ( (limen::Entity*) &entity == (limen::Entity*) &scene ) {
				if ( instance ) roots.emplace_back( &entity );
				if ( auto id = limen::description::idOf( entity ); !id.empty() && seen.insert( id ).second ) take( id, entity.name(), limen::record::captureRoot( entity ) );
				return;
			}
			if ( limen::record::ofPlayer( entity ) || underUnmakeable( entity ) ) return;
			// a spawn: what it is made from and under; under one with no ID, left out with all under it
			const auto* origin = limen::description::originOf( entity );
			limen::description::Spawn spawn;
			const bool spawned = origin && origin->spawn;
			if ( spawned && !limen::description::spawnOf( entity, spawn ) ) { unmakeable.insert( &entity ); ++out.unsaid; out.reasons["spawned under an entity with no persistent ID"].emplace_back( entity.name() ); return; }
			limen::Object* root = NULL;
			const bool node = limen::graph::nodeOf( entity, &root ) != NULL;
			if ( instance ) roots.emplace_back( &entity );
			if ( node && root == regions ) return; // the regions say their root's nodes, those away too
			auto id = limen::description::idOf( entity );
			if ( id.empty() || !seen.insert( id ).second ) return;
			// its record as the game spawned it: where it is always said, what is not said left out
			if ( spawned ) {
				out.spawns.emplace_back( std::move( spawn ) );
				take( id, entity.name(), limen::record::captureSpawned( entity ) );
				return;
			}
			auto capture = limen::record::capture( entity, ::placedAt( entity ) );
			// a whole file's instance that holds more: what of its tables changed, the rest unsaid
			if ( capture.kind == limen::record::Kind::COMPLEX && instance && !node ) { ++out.unsaid; out.reasons[capture.why].emplace_back( entity.name() ); capture = limen::record::captureRoot( entity ); }
			take( id, entity.name(), std::move( capture ) );
		} );
		// what the game removed of each instance, and the regions' nodes as they hold them
		for ( auto* root : roots ) {
			const auto& model = limen::graph::modelOf( *root );
			for ( int32_t node = 0, count = (int32_t) model.nodes.size(); node < count; ++node ) {
				const bool gone = limen::graph::gone( *root, node );
				if ( !gone && root != regions ) continue;
				const auto id = limen::description::idOf( *root, node );
				if ( id.empty() || !seen.insert( id ).second ) continue;
				if ( gone ) out.entries.emplace_back( limen::record::Entry{ id, limen::graph::nameOf( model, node ), limen::record::gone() } );
				else take( id, limen::graph::nameOf( model, node ), limen::WorldRegionBehavior::recordOf( scene, node ) );
			}
		}
		// placed entities the game removed
		for ( const auto& id : limen::record::goneOf( scene ) ) if ( seen.insert( id ).second ) out.entries.emplace_back( limen::record::Entry{ id, "", limen::record::gone() } );
	}

	// the scene's entities by persistent ID now: those a record is given to (not the player's), the roots of instances, and every ID, the player's too
	struct Present {
		limen::stl::unordered_map<limen::stl::string, limen::Object*> byId, roots;
		limen::stl::unordered_set<limen::stl::string> ids;
	};
	Present presentIn( limen::Scene& scene ) {
		Present present;
		scene.process( [&]( limen::Entity* each ) {
			auto& entity = each->as<limen::Object>();
			auto id = limen::description::idOf( entity );
			if ( id.empty() ) return;
			present.ids.insert( id );
			if ( limen::record::ofPlayer( entity ) ) return;
			if ( limen::graph::instanceOf( std::as_const( entity ) ) ) present.roots.emplace( id, &entity );
			present.byId.emplace( std::move( id ), &entity );
		} );
		return present;
	}
	// its assets in: a model, which a body is fitted to as it comes in, would undo a pose given before it
	bool loaded( limen::Object& entity ) {
		if ( !entity.hasComponent<limen::ObjectBehavior::State>() ) return true;
		const auto& load = entity.getComponent<limen::ObjectBehavior::State>().system.load;
		return load.progress >= load.total;
	}
	// whether what a record refers to is in
	bool referred( const limen::stl::vector<uint8_t>& bytes, const Present& present ) {
		for ( const auto& id : limen::record::referencesOf( bytes ) ) if ( !present.ids.count( id ) ) return false;
		return true;
	}

	// the save's spawns made again with their IDs, each once what it is under is in (the scene, a placed entity, another spawn)
	void respawn( limen::Scene& scene, Pending& p ) {
		limen::stl::unordered_map<limen::stl::string, limen::Object*> byId;
		scene.process( [&]( limen::Entity* each ) { if ( auto id = limen::description::idOf( *each ); !id.empty() ) byId.emplace( std::move( id ), &each->as<limen::Object>() ); } );
		for ( bool made = true; made && !p.spawns.empty(); ) {
			made = false;
			std::erase_if( p.spawns, [&]( const limen::description::Spawn& spawn ) {
				const auto parent = byId.find( spawn.parent );
				if ( parent == byId.end() ) return false;
				auto* entity = limen::description::respawn( *parent->second, spawn );
				if ( !entity ) {
					LIMEN_MSG_WARNING( "Save: spawn r{} was not made again: what it was made from ({}) is not there", spawn.id, spawn.source.empty() ? limen::stl::string( "its description" ) : spawn.source );
					++p.unmade;
					return true;
				}
				if ( auto id = limen::description::idOf( *entity ); !id.empty() ) byId.emplace( std::move( id ), entity );
				++p.made;
				made = true;
				return true;
			} );
		}
	}

	// the records whose entities are in, each given once its scripts have run and what it refers to is in; a node away with its region kept by the
	// regions for its return
	void give( limen::Scene& scene, Pending& p, double now, const Present& present ) {
		const auto& byId = present.byId;
		const auto& roots = present.roots;
		auto* regions = ::regionsOf( scene );
		std::erase_if( p.entries, [&]( const limen::record::Entry& entry ) {
			const bool gone = limen::record::isGone( entry.bytes );
			limen::Object* root = NULL;
			int32_t node = -1;
			if ( const auto found = byId.find( entry.id ); found != byId.end() ) {
				auto& entity = *found->second;
				if ( limen::graph::nodeOf( entity, &root ) && root ) node = limen::graph::nodeIn( *root, entity );
				if ( !gone ) {
					const double since = p.found.emplace( entity.uid(), now ).first->second;
					if ( !limen::record::ready( entity ) && now - since <= ::SCRIPTS_GRACE ) return false;
					if ( !::loaded( entity ) && now - since <= ::LOADS_GRACE ) return false;
					if ( !::referred( entry.bytes, present ) && now - since <= ::REFERENCES_GRACE ) return false;
					limen::record::apply( entity, entry.bytes );
					limen::record::settle( entity, entry.bytes );
					++p.given;
					return true;
				}
				// a placed one removed by the game: stays removed
				if ( node < 0 ) {
					entity.queueDeletion();
					limen::record::mark( scene, entry.id );
					++p.given;
					return true;
				}
			} else {
				// a node with no entity in: by its root's ID
				const auto [ scope, key ] = limen::description::split( entry.id );
				const auto at = key.empty() ? roots.end() : roots.find( scope );
				if ( at == roots.end() ) return false;
				root = at->second;
				node = limen::graph::nodeOf( limen::graph::modelOf( *root ), key );
				if ( node < 0 ) return false;
				if ( !gone ) {
					if ( root == regions && limen::WorldRegionBehavior::keep( scene, node, entry.bytes ) ) { ++p.kept; return true; }
					return false;
				}
			}
			// a node removed by the game: despawned, never respawned
			if ( limen::graph::entityOf( *root, node ) ) limen::graph::despawn( *root, node );
			if ( auto* instance = limen::graph::instanceOf( *root ) ) instance->gone.insert( limen::graph::keyOf( limen::graph::modelOf( *root ), node ) );
			++p.given;
			return true;
		} );
	}
}

pod::SaveReport limen::save::write( const limen::stl::string& wanted ) {
	pod::SaveReport report;
	if ( limen::scene::scenes.empty() ) { report.why = "there is no scene"; return report; }
	auto& scene = limen::scene::current();
	const auto& loaded = scene.getComponent<limen::SceneBehavior::State>();
	if ( loaded.name.empty() ) { report.why = "the scene has no name to be loaded again by"; return report; }
	if ( ::pending.active ) { report.why = "a save is still being given to the scene"; return report; }

	const uint64_t now = (uint64_t) std::time( nullptr );
	pod::Save save;
	save.name = ::nameOf( scene, loaded );
	save.scene = loaded.name;
	save.map = loaded.map;
	save.time = now;
	save.date = ::dateOf( now );
	save.file = "user://saves/" + ::fileNameOf( wanted.empty() ? save.name + "-" + limen::string::time( "%Y%m%d-%H%M%S", (std::time_t) now ) : wanted ) + LIMEN_PACK_SUFFIX;

	::Gathered gathered;
	::gather( scene, gathered );
	report.records = gathered.entries.size();
	report.spawned = gathered.spawns.size();
	report.unsaid = gathered.unsaid;
	report.reasons = gathered.reasons;

	limen::pack::Manifest manifest;
	manifest.name = save.name;
	manifest.scene = save.scene;
	manifest.map = save.map;
	manifest.time = save.time;
	limen::pack::Writer writer;
	writer.add( "records", limen::record::archive( ::scopeOf( save.scene, save.map ), gathered.entries ) );
	if ( !gathered.spawns.empty() ) writer.add( "spawned", ::bytesOf( gathered.spawns ) );
	// the player: where it is, its look, what its behaviors say
	if ( auto& player = scene.getPlayer(); (limen::Entity*) &player != (limen::Entity*) &scene ) {
		auto capture = limen::record::captureSpawned( player.as<limen::Object>() );
		if ( capture.kind == limen::record::Kind::DIRTY ) writer.add( "player", capture.bytes );
	}
	if ( const auto icon = ::iconOf(); !icon.empty() ) {
		manifest.icon = "icon.png";
		writer.add( manifest.icon, icon );
		save.icon = save.file + "/" + manifest.icon;
	}
	writer.add( "pack.json", limen::pack::bytesOf( manifest ), limen::pack::Format::NATIVE );
	limen::io::mkdir( "user://saves/" );
	if ( !writer.write( save.file ) ) { report.why = "it could not be written to " + save.file; return report; }
	report.save = std::move( save );
	return report;
}

limen::stl::string limen::save::load( const limen::stl::string& name ) {
	auto file = name.find( "://" ) == limen::stl::string::npos ? "user://saves/" + name : name;
	if ( !file.ends_with( LIMEN_PACK_SUFFIX ) ) file += LIMEN_PACK_SUFFIX;
	if ( !limen::vfs::exists( file ) ) return "there is no save at " + file;
	limen::pack::Manifest manifest;
	if ( !limen::pack::manifestOf( file, manifest ) || manifest.scene.empty() ) return file + " is not a save";
	limen::pack::Reader reader;
	if ( !reader.open( file ) ) return file + ": " + reader.why;
	limen::stl::vector<uint8_t> records, player;
	const auto* entry = reader.find( "records" );
	if ( !entry || !reader.read( *entry, records ) ) return file + " has no records";
	if ( const auto* own = reader.find( "player" ) ) reader.read( *own, player );
	limen::stl::vector<limen::record::Entry> entries;
	limen::stl::string why;
	if ( !limen::record::unarchive( records, ::scopeOf( manifest.scene, manifest.map ), entries, &why ) ) return file + " is not usable: " + why;
	const bool older = ( !player.empty() && !limen::record::readable( player ) ) || std::any_of( entries.begin(), entries.end(), []( const limen::record::Entry& entry ) { return !limen::record::readable( entry.bytes ); } );
	if ( older ) return file + " is not usable: its records are of another version of the format";
	limen::stl::vector<limen::description::Spawn> spawns;
	if ( const auto* made = reader.find( "spawned" ) ) {
		limen::stl::vector<uint8_t> bytes;
		if ( !reader.read( *made, bytes ) || !::spawnsOf( bytes, spawns ) ) return file + " is not usable: its spawned entities cannot be read";
	}

	::pending = {};
	::pending.active = true;
	::pending.file = file;
	::pending.scene = manifest.scene;
	::pending.map = manifest.map;
	::pending.from = limen::scene::scenes.empty() ? 0 : limen::scene::current().uid();
	::pending.spawns = std::move( spawns );
	::pending.entries = std::move( entries );
	::pending.player = std::move( player );
	::pending.asked = limen::time::current;
	::held = true;
	limen::gui::overlay( "save", ::cover );
	pod::payloads::sceneLoad load;
	load.scene = manifest.scene;
	load.map = manifest.map;
	limen::hook::call( "game:Scene.Load", load );
	return "";
}

double limen::save::arrived() { return ::arrivedAt; }
bool limen::save::travelled( size_t scene ) { return scene && ( scene == ::travelledTo || ( ::pending.active && ::pending.travels && scene != ::pending.from ) ); }
namespace {
	// what a level change's landmark name means where it is: of those named so, the first of its kind where it says one, else the first
	limen::Entity* landmarkOf( limen::Entity& from, const limen::stl::string& name, const limen::stl::string& kind ) {
		auto* state = name.empty() ? nullptr : limen::io::stateOf( from );
		if ( !state ) return nullptr;
		const auto found = limen::io::targets( *state, name, &from );
		if ( found.empty() ) return nullptr;
		if ( !kind.empty() ) for ( auto* e : found ) if ( e->hasComponent<limen::io::Links>() && limen::string::lowercase( e->getComponent<limen::io::Links>().kind ) == limen::string::lowercase( kind ) ) return e;
		return found.front();
	}
}
namespace {
	// what a holder holds as a level change carries it: a spawn's what it was made from, one the map placed (a gun taken from its pedestal) its
	// description and the layers over it as one; its record as one spawned (where it is always said)
	limen::stl::vector<::Pending::Carried> carriedBy( limen::Object& holder ) {
		limen::stl::vector<::Pending::Carried> carried;
		for ( auto* item : limen::inventory::items( holder ) ) {
			if ( !item ) continue;
			::Pending::Carried c;
			c.id = limen::description::idOf( *item );
			c.name = item->name();
			if ( !limen::description::spawnOf( *item, c.spawn ) ) {
				const auto* origin = limen::description::originOf( *item );
				if ( !origin || !origin->description ) { LIMEN_MSG_WARNING( "Save: {} is not carried: it has no description", c.name ); continue; }
				limen::description::Description whole = *origin->description;
				for ( const auto* over : origin->over ) if ( over ) limen::description::overlay( whole, *over );
				for ( const auto& own : origin->own ) if ( own ) limen::description::overlay( whole, *own );
				c.spawn.source = whole.source;
				c.spawn.description = limen::description::toStream( whole );
			}
			c.spawn.id = 0; // (the new map's next)
			auto capture = limen::record::captureSpawned( *item );
			if ( capture.kind == limen::record::Kind::DIRTY ) c.record = std::move( capture.bytes );
			carried.emplace_back( std::move( c ) );
		}
		return carried;
	}
	// a level change's carried things made in the new map, their records given as any, the player's references to them the new ones'
	void carry( limen::Scene& scene, Pending& p ) {
		limen::stl::unordered_map<limen::stl::string, limen::stl::string> to;
		for ( auto& c : p.carried ) {
			auto* item = limen::description::respawn( scene.as<limen::Object>(), c.spawn );
			if ( !item ) { LIMEN_MSG_WARNING( "Save: {} was not carried to {}: what it was made from ({}) is not there", c.name, p.map, c.spawn.source.empty() ? limen::stl::string( "its description" ) : c.spawn.source ); ++p.unmade; continue; }
			++p.made;
			const auto id = limen::description::idOf( *item );
			if ( id.empty() ) continue;
			if ( !c.id.empty() ) to[c.id] = id;
			if ( c.record.empty() ) continue;
			p.entries.emplace_back( limen::record::Entry{ id, c.name, std::move( c.record ) } );
			p.carrying.insert( id );
		}
		p.carried.clear();
		if ( !p.player.empty() ) p.player = limen::record::withReferences( p.player, to );
	}
}
limen::stl::string limen::save::travel( const limen::stl::string& map, const limen::stl::string& landmark, const limen::stl::string& landmarkKind ) {
	if ( limen::scene::scenes.empty() || map.empty() ) return "no scene, or no map";
	auto& scene = limen::scene::current();
	const auto& loaded = scene.getComponent<limen::SceneBehavior::State>();
	// a name alone: beside the map it has, as its file is (valve://maps/testchmb_a_00.bsp -> valve://maps/testchmb_a_01.bsp)
	limen::stl::string next = map;
	if ( next.find( '/' ) == limen::stl::string::npos && next.find( ':' ) == limen::stl::string::npos && !loaded.map.empty() ) {
		const auto slash = loaded.map.rfind( '/' );
		const auto dot = loaded.map.rfind( '.' );
		next = ( slash == limen::stl::string::npos ? limen::stl::string() : loaded.map.substr( 0, slash + 1 ) ) + map + ( dot != limen::stl::string::npos && ( slash == limen::stl::string::npos || dot > slash ) ? loaded.map.substr( dot ) : limen::stl::string() );
	}
	// the player: its record, where it is from the landmark here, what it holds
	limen::stl::vector<uint8_t> record;
	pod::Vector3f offset = {};
	limen::stl::vector<::Pending::Carried> carried;
	if ( auto& player = scene.getPlayer(); (limen::Entity*) &player != (limen::Entity*) &scene ) {
		auto capture = limen::record::captureSpawned( player.as<limen::Object>() );
		if ( capture.kind == limen::record::Kind::DIRTY ) record = std::move( capture.bytes );
		if ( auto* mark = ::landmarkOf( player, landmark, landmarkKind ); mark && mark->hasComponent<pod::Transform<>>() ) offset = limen::transform::flatten( player.getComponent<pod::Transform<>>() ).position - limen::transform::flatten( mark->getComponent<pod::Transform<>>() ).position;
		carried = ::carriedBy( player.as<limen::Object>() );
	}
	::pending = {};
	::pending.active = true;
	::pending.file = "a level change to " + next;
	::pending.scene = loaded.name;
	::pending.map = next;
	::pending.from = scene.uid();
	::pending.player = std::move( record );
	::pending.landmark = landmark;
	::pending.landmarkKind = landmarkKind;
	::pending.offset = offset;
	::pending.carried = std::move( carried );
	::pending.travels = true;
	::pending.asked = limen::time::current;
	::held = true;
	limen::gui::overlay( "save", ::cover );
	pod::payloads::sceneLoad load;
	load.scene = loaded.name;
	load.map = next;
	limen::hook::call( "game:Scene.Load", load );
	return "";
}

limen::stl::vector<pod::Save> limen::save::list() {
	limen::stl::vector<pod::Save> saves;
	for ( const auto& listed : limen::vfs::list( "user://saves/", LIMEN_PACK_SUFFIX ) ) {
		const auto file = "user://saves/" + limen::io::filename( listed );
		if ( std::any_of( saves.begin(), saves.end(), [&]( const pod::Save& s ) { return s.file == file; } ) ) continue;
		limen::pack::Manifest manifest;
		if ( !limen::pack::manifestOf( file, manifest ) || manifest.scene.empty() ) continue;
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

limen::stl::string limen::save::status() {
	if ( !::pending.active ) return ::last.empty() ? "no save loaded" : ::last;
	return FMT_FORMAT( "{}: {} spawned to make, {} made, {} records to give, {} given, {} kept for entities away{}", ::pending.file, ::pending.spawns.size(), ::pending.made, ::pending.entries.size(), ::pending.given, ::pending.kept, ::pending.player.empty() ? "" : ", the player's to give" );
}

bool limen::save::holding() { return ::held; }
namespace {
	std::optional<limen::stl::string> requested; // (a save asked for this frame, by name)
}
void limen::save::request( const limen::stl::string& name ) { ::requested = name; }
void limen::save::tick() {
	if ( ::requested ) {
		const auto name = *::requested;
		::requested.reset();
		const auto report = limen::save::write( name );
		if ( !report.why.empty() ) LIMEN_MSG_WARNING( "Save: {} was not written: {}", name, report.why );
	}
	auto& p = ::pending;
	if ( !p.active || limen::scene::scenes.empty() ) { ::held = false; return; }
	auto& scene = limen::scene::current();
	const double now = limen::time::current;
	if ( scene.uid() == p.from ) {
		// not in yet
		if ( now - p.asked < ::ASKED_MOST ) return;
		::last = FMT_FORMAT( "{} was not given: its scene {} {} did not come in", p.file, p.scene, p.map );
		LIMEN_MSG_WARNING( "Save: {}", ::last );
		p = {};
		::held = false;
		return;
	}
	const auto& loaded = scene.getComponent<limen::SceneBehavior::State>();
	if ( loaded.name != p.scene || loaded.map != p.map ) {
		::last = FMT_FORMAT( "{} was not given: {} {} was loaded in its place", p.file, loaded.name, loaded.map );
		LIMEN_MSG_WARNING( "Save: {}", ::last );
		p = {};
		::held = false;
		return;
	}
	if ( p.started < 0 ) {
		p.started = now;
		if ( p.travels ) ::travelledTo = scene.uid();
		// the scene's runtime IDs counted from above the save's spawns, before a script spawns another
		auto& spawns = scene.getComponent<limen::description::Spawns>();
		for ( const auto& spawn : p.spawns ) spawns.highest = std::max( spawns.highest, spawn.id );
	}
	if ( now - p.checked < 0.25 ) return;
	p.checked = now;
	// the spawns made again first: the records are given to them as to any
	if ( !p.spawns.empty() ) ::respawn( scene, p );
	const auto present = ::presentIn( scene );
	// the player's once it spawns, its scripts have run and what it refers to is in
	auto& player = scene.getPlayer();
	if ( (limen::Entity*) &player != (limen::Entity*) &scene ) {
		if ( p.spawned < 0 ) p.spawned = now;
		auto& object = player.as<limen::Object>();
		if ( !p.carried.empty() ) ::carry( scene, p );
		const bool ready = limen::record::ready( object ) || now - p.spawned > ::SCRIPTS_GRACE;
		const bool loaded = ::loaded( object ) || now - p.spawned > ::LOADS_GRACE;
		const bool referred = ::referred( p.player, present ) || now - p.spawned > ::REFERENCES_GRACE;
		// (what it holds has its own first: an item not yet said to be held by it is let go of as it reads its list)
		const bool carriedIn = std::none_of( p.entries.begin(), p.entries.end(), [&]( const limen::record::Entry& entry ) { return p.carrying.count( entry.id ) > 0; } ) || now - p.spawned > ::LOADS_GRACE;
		if ( !p.player.empty() && ready && loaded && referred && carriedIn ) {
			limen::record::apply( object, p.player );
			limen::record::settle( object, p.player );
			p.player.clear();
			p.playerGiven = true;
		}
		// a level change's: by its landmark in the new map as it was by the old one's
		if ( p.travels && !p.placed && p.player.empty() ) {
			p.placed = true;
			limen::Entity* landmark = ::landmarkOf( object, p.landmark, p.landmarkKind );
			if ( landmark && landmark->hasComponent<pod::Transform<>>() ) {
				// (its body follows its entity, as a teleport's)
				object.getComponent<pod::Transform<>>().position = limen::transform::flatten( landmark->getComponent<pod::Transform<>>() ).position + p.offset;
				object.wake();
				::arrivedAt = limen::time::simulation::current;
			} else if ( !p.landmark.empty() ) LIMEN_MSG_WARNING( "Save: the level change's landmark {} is not in {}", p.landmark, p.map );
		}
	}
	if ( !p.entries.empty() ) ::give( scene, p, now, present );
	// covered while what is in waits for what it is given: the player's record, the spawns, the records of the entities in
	const bool waiting = !p.player.empty() || !p.spawns.empty() || std::any_of( p.entries.begin(), p.entries.end(), [&]( const limen::record::Entry& entry ) { return present.byId.count( entry.id ) > 0; } );
	::held = waiting && now - p.started < ::HOLD_MOST;
	// all made and given, or what is left has had the time the scene takes to come in (its delayed files, its instances' models): none of it is there
	const bool settled = p.spawned >= 0 ? now - p.spawned > 15.0 : now - p.started > 30.0;
	if ( !( p.entries.empty() && p.player.empty() && p.spawns.empty() ) && !settled ) return;
	::last = FMT_FORMAT( "{}: {} spawned made again{}, {} records given, {} kept for entities away, {} with no entity{}", p.file, p.made, ( p.unmade + p.spawns.size() ) > 0 ? FMT_FORMAT( " ({} not)", p.unmade + p.spawns.size() ) : limen::stl::string(), p.given, p.kept, p.entries.size(), p.playerGiven ? ", the player's given" : p.player.empty() ? "" : ", the player's not (no player)" );
	if ( p.entries.empty() && p.player.empty() && p.spawns.empty() && !p.unmade ) { LIMEN_MSG_INFO( "Save: {}", ::last ); }
	else { LIMEN_MSG_WARNING( "Save: {}{}", ::last, p.entries.empty() ? limen::stl::string() : ", the first " + p.entries.front().id ); }
	p = {};
	::held = false;
}

namespace {
	limen::stl::string command( const limen::stl::vector<limen::stl::string>& arguments ) {
		const limen::stl::string verb = arguments.empty() ? "" : arguments[0];
		if ( verb == "load" ) {
			if ( arguments.size() < 2 ) return "usage: save load <name|file>";
			const auto why = limen::save::load( arguments[1] );
			return why.empty() ? "loading " + arguments[1] : "error: " + why;
		}
		if ( verb == "list" ) {
			limen::stl::string out;
			for ( const auto& save : limen::save::list() ) out += FMT_FORMAT( "{}{}  {}  {}{}", out.empty() ? "" : "\n", save.date, save.name, save.file, save.icon.empty() ? "" : " (pictured)" );
			return out.empty() ? "no saves" : out;
		}
		if ( verb == "status" ) return limen::save::status();
		const auto report = limen::save::write( verb );
		if ( report.save.file.empty() ) return "error: " + report.why;
		auto out = FMT_FORMAT( "saved records={} spawned={} not_said={} to {}", report.records, report.spawned, report.unsaid, report.save.file );
		for ( const auto& [ why, names ] : report.reasons ) out += FMT_FORMAT( "\n  {} {}: {}", names.size(), why, limen::string::join( names, ", " ) );
		return out;
	}
	static limen::init::Registration saveCommand( []{
		limen::console::registerCommand( "save", "Saved games (user://saves/): `save [name]` the scene as it is (the records it holds, and the entities that hold what a record cannot say, by why), `save load <name|file>`, `save list`, `save status` (what the last load gave)", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string { return ::command( arguments ); } );
	} );
}
