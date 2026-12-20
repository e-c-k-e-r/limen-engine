#include "behavior.h"
#include <uf/engine/description/description.h>

#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/object/freeze.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/object/behaviors/graph.h>
#include <uf/engine/object/behaviors/lua.h>
#include <uf/engine/graph/residency.h>
#if !UF_ENV_DREAMCAST
#include <uf/engine/gi/static.h>
#endif
#include <uf/engine/graph/spawn.h>
#include <uf/engine/record/entity.h>
#include <uf/engine/record/archive.h>
#include <uf/utils/memory/map.h>
#include <uf/engine/io/io.h>
#include <uf/utils/io/file.h>
#include <uf/utils/memory/unordered_set.h>
#include "../../audio/emitter/behavior.h"
#include "../../light/behavior.h"
#include <uf/utils/debug/draw.h>
#include <uf/utils/io/console.h>
#include <uf/utils/math/physics/narrowphase/ray.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/time/time.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <limits>
#include <sstream>

namespace {
	void streamed( ext::WorldRegionBehavior::Metadata& );
}

UF_BEHAVIOR_REGISTER_CPP(ext::WorldRegionBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::WorldRegionBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	// What a policy name is made of: the measures that are asked for, joined by + (`path+view`)
	struct Policy {
		bool distance = false, hops = false, path = false, view = false, pvs = false;
		bool alone() const { return int( distance ) + int( hops ) + int( path ) + int( view ) + int( pvs ) <= 1; }
	};
	Policy policyOf( const uf::stl::string& name ) {
		Policy policy;
		size_t from = 0;
		while ( from <= name.size() ) {
			const size_t to = std::min( name.find( '+', from ), name.size() );
			const auto word = name.substr( from, to - from );
			if ( word == "hops" ) policy.hops = true;
			else if ( word == "path" ) policy.path = true;
			else if ( word == "view" ) policy.view = true;
			else if ( word == "distance" ) policy.distance = true;
			else if ( word == "pvs" ) policy.pvs = true;
			from = to + 1;
		}
		if ( !policy.distance && !policy.hops && !policy.path && !policy.view && !policy.pvs ) policy.distance = true;
		// portals are counted, not in metres
		if ( policy.hops && !policy.alone() ) policy.hops = false;
		return policy;
	}
	// a policy by its name, "auto" what the world has: what each region sees (a BSP's PVS), else portals to walk (Dark's rooms), else distance
	Policy policyFor( const ext::WorldRegionBehavior::Metadata& metadata, const uf::stl::string& name ) {
		if ( name != "auto" ) return ::policyOf( name );
		const auto& map = metadata.regions.map;
		bool sees = false, links = false;
		for ( uf::region::Id id = 0; id < map.size() && !sees; ++id ) { sees = !map.visible( id ).empty(); links = links || !map.neighbours( id ).empty(); }
		return ::policyOf( sees ? "pvs" : links ? "path" : "distance" );
	}
	float defaultLoad( const Policy& policy ) { return policy.hops ? 2.0f : ( policy.pvs ? 60.0f : 40.0f ); }
	float defaultKeep( const Policy& policy ) { return policy.hops ? 3.0f : ( policy.pvs ? 75.0f : 50.0f ); }
	// what is kept to when only what is loaded to is said: a portal more, or a quarter more of the way
	float keepFor( const Policy& policy, float load ) { return policy.hops ? load + 1.0f : load * 1.25f; }

	uf::stl::vector<uf::Object*>& instances() {
		static auto* list = new uf::stl::vector<uf::Object*>;
		return *list;
	}

	// where the controller is in the space of the graph's entity (a translation: where the world is)
	pod::Vector3f viewerOf( const ext::WorldRegionBehavior::Metadata& metadata ) {
		auto& controller = uf::scene::getCurrentScene().getController();
		pod::Vector3f position = uf::transform::flatten( controller.getComponent<pod::Transform<>>() ).position;
		if ( auto* host = uf::Entity::find( metadata.host ); host && host->hasComponent<pod::Transform<>>() ) position = position - uf::transform::flatten( host->getComponent<pod::Transform<>>() ).position;
		return position;
	}

	bool findRegions( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::WorldRegionBehavior::Metadata>();
		auto tryGraph = [&]( uf::Entity* entity ) -> bool {
			if ( !entity || !entity->hasComponent<pod::Graph>() ) return false;
			auto& graph = entity->getComponent<pod::Graph>();
			if ( graph.nodes.empty() || ( metadata.built && metadata.host == entity->getUid() && metadata.nodes == graph.nodes.size() ) ) return false;
			uf::region::GraphRegions regions;
			if ( uf::region::fromGraph( graph, regions ) == 0 && uf::graph::worldDrawCount( graph ) == 0 ) return false;
			metadata.regions = std::move( regions );
			metadata.host = entity->getUid();
			metadata.nodes = graph.nodes.size();
			metadata.built = true;
			metadata.streamer = uf::region::Streamer();
			metadata.activity = uf::region::Streamer();
			metadata.geometry = uf::region::Streamer();
			metadata.worldStreamer = uf::region::Streamer();
			metadata.drawCount = 0;
			metadata.evictRetry.clear();
			for ( auto& members : metadata.regions.members ) for ( int32_t node : members ) if ( node < (int32_t) graph.nodes.size() && graph.nodes[node].mesh >= 0 ) metadata.evictRetry.insert( graph.nodes[node].mesh );
			UF_MSG_DEBUG_IN( Scene, "Regions: {} of {} ({} nodes, {} portals that name nothing)", metadata.regions.map.size(), graph.name, graph.nodes.size(), metadata.regions.unresolved );
			return true;
		};
		for ( uf::Entity* entity = &self; entity; entity = entity->hasParent() ? &entity->getParent() : nullptr ) if ( tryGraph( entity ) ) return true;
		auto& scene = uf::scene::getCurrentScene();
		if ( tryGraph( &scene ) ) return true;
		for ( auto* entity : scene.getGraph() ) if ( tryGraph( entity ) ) return true;
		return false;
	}

	size_t showMembers( ext::WorldRegionBehavior::Metadata& metadata, uf::region::Id id, bool shown ) {
		auto* host = uf::Entity::find( metadata.host );
		if ( !host || !host->hasComponent<pod::Graph>() ) return 0;
		auto& graph = host->getComponent<pod::Graph>();
		size_t changed = 0;
		for ( int32_t node : metadata.regions.members[id] ) if ( node < (int32_t) graph.nodes.size() ) changed += uf::graph::setHidden( graph, graph.nodes[node], !shown );
		return changed;
	}

	// freeze or thaw entities of a region, returns how many changed
	size_t freezeMembers( ext::WorldRegionBehavior::Metadata& metadata, uf::region::Id id, bool frozen ) {
		auto* host = uf::Entity::find( metadata.host );
		if ( !host || !host->hasComponent<pod::Graph>() ) return 0;
		auto& graph = host->getComponent<pod::Graph>();
		size_t changed = 0;
		for ( int32_t node : metadata.regions.members[id] ) {
			if ( node >= (int32_t) graph.nodes.size() || !graph.nodes[node].entity ) continue;
			auto& entity = *graph.nodes[node].entity;
			if ( frozen && uf::object::persists( entity ) ) continue;
			if ( entity.frozen() == frozen ) continue;
			uf::object::freeze( entity, frozen );
			++changed;
		}
		return changed;
	}

	// the meshes that the nodes of a region draw with (once each, by their number in the graph)
	uf::stl::vector<int32_t> meshesOf( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph, uf::region::Id id ) {
		uf::stl::vector<int32_t> meshes;
		for ( int32_t node : metadata.regions.members[id] ) {
			if ( node >= (int32_t) graph.nodes.size() ) continue;
			const int32_t mesh = graph.nodes[node].mesh;
			if ( mesh >= 0 && std::find( meshes.begin(), meshes.end(), mesh ) == meshes.end() ) meshes.push_back( mesh );
		}
		return meshes;
	}
	// a console argument as a number, 0 if none (std::stof throws on text)
	float number( const uf::stl::string& text ) {
		return std::strtof( text.c_str(), NULL );
	}

	pod::Graph* graphOf( ext::WorldRegionBehavior::Metadata& metadata ) {
		auto* host = uf::Entity::find( metadata.host );
		return host && host->hasComponent<pod::Graph>() ? &host->getComponent<pod::Graph>() : NULL;
	}

	void buildDraws( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph ) {
		metadata.drawMap = uf::region::Map();
		metadata.drawRooms.clear();
		metadata.worldStreamer = uf::region::Streamer();
		metadata.orphans = 0;
		uf::stl::vector<pod::Vector3f> lo, hi;
		uf::stl::vector<uint32_t> chunkOf;
		if ( !uf::graph::worldDrawBoxes( graph, lo, hi, &chunkOf ) ) { metadata.drawCount = 0; return; }
		for ( size_t draw = 0; draw < lo.size(); ++draw ) {
			uf::region::Region region;
			region.bounds.lo = lo[draw]; region.bounds.hi = hi[draw]; region.bounds.valid = true;
			region.key = draw;
			metadata.drawMap.add( region );
		}
		metadata.drawRooms.resize( lo.size() );
		// a world its importer cut into chunks of regions (Source's clusters) says which a draw is of: those, not what its box overlaps
		const auto& chunks = graph.made.chunks;
		for ( size_t draw = 0; draw < lo.size(); ++draw ) {
			if ( draw < chunkOf.size() && chunkOf[draw] < chunks.size() ) {
				for ( const auto cluster : chunks[chunkOf[draw]] ) {
					const auto id = metadata.regions.map.find( (uint64_t) cluster );
					if ( id != uf::region::NONE ) metadata.drawRooms[draw].push_back( id );
				}
			}
			if ( metadata.drawRooms[draw].empty() ) metadata.regions.map.overlapping( metadata.drawMap.at( (uf::region::Id) draw ).bounds, metadata.drawRooms[draw] );
			metadata.orphans += metadata.drawRooms[draw].empty();
		}
		metadata.drawCount = lo.size();
	}

	bool drawInMemory( pod::Graph& graph, size_t draw ) {
		const int32_t index = graph.settings.stream.world;
		if ( index < 0 || index >= (int32_t) graph.nodes.size() ) return true;
		const int32_t mesh = graph.nodes[index].mesh;
		if ( mesh < 0 || mesh >= (int32_t) graph.primitives.size() ) return true;
		auto& primitives = uf::graph::getStorage( graph ).primitives.map[graph.primitives[mesh]];
		return draw >= primitives.size() || primitives[draw].drawCommand.indices > 0 || primitives[draw].lod.levels[0].indices == 0;
	}

	size_t missingNear( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph, const pod::Vector3f& at, float metres, size_t* wanted = NULL ) {
		size_t missing = 0, near = 0;
		for ( uf::region::Id id = 0; id < metadata.drawMap.size(); ++id ) {
			const auto state = metadata.worldStreamer.state( id );
			if ( state != uf::region::Streamer::RESIDENT && state != uf::region::Streamer::LOADING ) continue;
			if ( metadata.drawMap.at( id ).bounds.distance( at ) > metres ) continue;
			++near;
			missing += !drawInMemory( graph, id );
		}
		if ( wanted ) *wanted = near;
		return missing;
	}

	// the viewer is held or let go, what is held belongs to one entity
	void holdViewer( ext::WorldRegionBehavior::Metadata& metadata, bool held ) {
		if ( held ) {
			auto& scene = uf::scene::getCurrentScene();
			auto& controller = scene.getController();
			if ( metadata.holdUid != 0 || controller.getUid() == scene.getUid() ) return;
			// freeze the entity, not the body: the script sets velocity every tick
			uf::object::freeze( controller.as<uf::Object>(), true );
			metadata.holdUid = controller.getUid();
			metadata.holdSince = uf::time::current;
		} else if ( metadata.holdUid != 0 ) {
			if ( auto* entity = uf::Entity::find( metadata.holdUid ) ) uf::object::freeze( entity->as<uf::Object>(), false );
			metadata.holdUid = 0;
		}
	}

	struct DrawProvider : uf::region::Provider {
		ext::WorldRegionBehavior::Metadata& metadata;
		explicit DrawProvider( ext::WorldRegionBehavior::Metadata& metadata ) : metadata( metadata ) {}
		void load( uf::region::Id id ) override { metadata.worldStreamer.loaded( id ); }
		void unload( uf::region::Id id ) override { metadata.worldStreamer.unloaded( id ); }
	};

	// where the map put each node's entity, taken once before anything touched the entities
	void takeBaselines( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph ) {
		for ( auto& members : metadata.regions.members ) for ( int32_t node : members ) {
			if ( node >= (int32_t) graph.nodes.size() || !graph.nodes[node].entity || metadata.baselines.count( node ) > 0 ) continue;
			auto& entity = graph.nodes[node].entity->as<uf::Object>();
			if ( entity.hasComponent<pod::Transform<>>() ) metadata.baselines[node] = entity.getComponent<pod::Transform<>>();
		}
	}

	// takes a region's entities out of the scene, keeping what of them isn't what they are made again as
	// 2: one can't say what it holds, left as is for the `freeze` ring
	uint8_t takeMembers( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph, uf::region::Id id ) {
		uf::stl::vector<std::pair<int32_t, uf::stl::vector<uint8_t>>> kept;
		for ( int32_t node : metadata.regions.members[id] ) {
			if ( node >= (int32_t) graph.nodes.size() || !graph.nodes[node].entity ) continue;
			auto& entity = graph.nodes[node].entity->as<uf::Object>();
			if ( uf::object::persists( entity ) ) return 2;
			auto found = metadata.baselines.find( node );
			auto capture = uf::record::capture( entity, found != metadata.baselines.end() ? found->second : graph.nodes[node].transform );
			if ( capture.kind == uf::record::Kind::COMPLEX ) {
				if ( metadata.settings.debug.log ) UF_MSG_DEBUG_IN( Scene, "Regions: {} of region {} is not let go of: {}", graph.nodes[node].name, metadata.regions.map.at( id ).key, capture.why );
				return 2;
			}
			if ( capture.kind == uf::record::Kind::DIRTY ) kept.emplace_back( node, std::move( capture.bytes ) );
		}
		for ( int32_t node : metadata.regions.members[id] ) { metadata.records.erase( node ); metadata.waiting.erase( node ); }
		for ( auto& [node, bytes] : kept ) { metadata.entityStats.bytes += bytes.size(); metadata.records[node] = std::move( bytes ); }
		for ( int32_t node : metadata.regions.members[id] ) uf::graph::despawn( graph, node );
		return 1;
	}

	// remake a region's entities a few nodes a look, true when whole
	bool bringMembers( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph, uf::region::Id id, size_t& cursor, size_t& budget, const std::chrono::steady_clock::time_point& deadline ) {
		const auto& members = metadata.regions.members[id];
		while ( cursor < members.size() && budget > 0 ) {
			const auto began = std::chrono::steady_clock::now();
			const size_t made = uf::graph::spawn( graph, members[cursor++] );
			const auto ended = std::chrono::steady_clock::now();
			if ( const double took = std::chrono::duration<double, std::milli>( ended - began ).count(); made > 0 && took > metadata.entityStats.worstNode ) { metadata.entityStats.worstNode = took; metadata.entityStats.worstName = graph.nodes[members[cursor - 1]].name; }
			metadata.entityStats.made += made;
			budget = made >= budget || ended >= deadline ? 0 : budget - made;
		}
		if ( cursor < members.size() ) return false;
		for ( int32_t node : members ) {
			auto found = metadata.records.find( node );
			if ( found == metadata.records.end() ) continue;
			auto& waiting = metadata.waiting[node];
			waiting.bytes = std::move( found->second );
			waiting.since = uf::time::current;
			metadata.records.erase( found );
		}
		return true;
	}

	// records wait for their entities: given when the scripts have run (bound a little after creation) or after a few seconds regardless
	void giveRecords( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph ) {
		for ( auto it = metadata.waiting.begin(); it != metadata.waiting.end(); ) {
			auto* entity = it->first < (int32_t) graph.nodes.size() ? graph.nodes[it->first].entity : NULL;
			if ( !entity ) { it = metadata.waiting.erase( it ); continue; } // taken out again before it was given
			auto& object = entity->as<uf::Object>();
			auto& waiting = it->second;
			const bool late = uf::time::current - waiting.since > 3.0;
			if ( uf::record::ready( object ) || late ) {
				if ( late && !uf::record::ready( object ) ) UF_MSG_WARNING( "Regions: the scripts of {} have not said what they hold in 3 s: its record is given as it is", graph.nodes[it->first].name );
				uf::record::apply( object, waiting.bytes );
				uf::record::settle( object, waiting.bytes );
				it = metadata.waiting.erase( it );
			} else ++it;
		}
	}

	// record of what of a node's entity is not as its map made it, the player is not a region's
	uf::record::Capture captureOf( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph, int32_t node ) {
		auto& entity = graph.nodes[node].entity->as<uf::Object>();
		if ( uf::object::persists( entity ) ) {
			uf::record::Capture capture;
			capture.why = "persists";
			return capture; // complex
		}
		auto found = metadata.baselines.find( node );
		return uf::record::capture( entity, found != metadata.baselines.end() ? found->second : graph.nodes[node].transform );
	}

	// records of all the regions' entities for saving, `complex` is how many could not be said
	uf::stl::vector<uf::record::Entry> gatherRecords( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph, size_t& complex ) {
		uf::stl::vector<uf::record::Entry> entries;
		uf::stl::unordered_set<int32_t> seen;
		for ( auto& members : metadata.regions.members ) for ( int32_t node : members ) {
			if ( node < 0 || node >= (int32_t) graph.nodes.size() || !seen.insert( node ).second ) continue;
			uf::record::Entry entry;
			entry.id = uf::graph::idOf( graph, node );
			if ( entry.id.empty() ) continue; // (it says another's ID: nothing to give it back by)
			entry.node = node;
			entry.name = graph.nodes[node].name;
			auto waiting = metadata.waiting.find( node );
			auto kept = metadata.records.find( node );
			if ( graph.nodes[node].gone ) { entry.bytes = uf::record::gone(); entries.emplace_back( std::move( entry ) ); continue; } // (the game took it out)
			if ( waiting != metadata.waiting.end() ) entry.bytes = waiting->second.bytes;
			else if ( graph.nodes[node].entity ) {
				auto capture = captureOf( metadata, graph, node );
				if ( capture.kind == uf::record::Kind::COMPLEX ) { ++complex; continue; }
				if ( capture.kind == uf::record::Kind::PRISTINE ) continue;
				entry.bytes = std::move( capture.bytes );
			} else if ( kept != metadata.records.end() ) entry.bytes = kept->second;
			// what was sent to it while it is away, beside what it holds
			if ( !graph.nodes[node].entity && graph.root.entity ) if ( auto* state = uf::io::stateOf( *graph.root.entity ) ) {
				uf::record::Writer mail;
				if ( uf::io::packMail( *state, uf::io::idOf( graph, node ), mail ) ) entry.bytes = uf::record::withSection( entry.bytes, uf::io::section(), mail.data() );
			}
			if ( entry.bytes.empty() ) continue;
			entries.emplace_back( std::move( entry ) );
		}
		return entries;
	}

	// the scene's placed entities that are not a graph's nodes (its file's, the files it lists, their entities), by their IDs: each what it is made at, as
	// its description says
	uf::stl::vector<std::pair<uf::stl::string, uf::Object*>> placedOf() {
		uf::stl::vector<std::pair<uf::stl::string, uf::Object*>> out;
		uf::scene::getCurrentScene().process( [&]( uf::Entity* entity ) {
			auto& object = entity->as<uf::Object>();
			if ( uf::graph::nodeOf( object ) ) return;
			if ( auto id = uf::description::idOf( object ); !id.empty() && id.find( '#' ) != uf::stl::string::npos ) out.emplace_back( std::move( id ), &object );
		});
		return out;
	}
	pod::Transform<> madeAt( uf::Object& entity ) {
		pod::Transform<> at = {};
		const auto* made = uf::description::originOf( entity );
		if ( !made || !made->description ) return at;
		const auto chain = made->description->chain();
		const auto first = [&]( uint8_t bit ) -> const uf::description::Description* { for ( const auto* link : chain ) if ( link->transformSet & bit ) return link; return nullptr; };
		if ( const auto* d = first( uf::description::Description::POSITION ) ) at.position = d->transform.position;
		if ( const auto* d = first( uf::description::Description::ORIENTATION ) ) at.orientation = d->transform.orientation;
		if ( const auto* d = first( uf::description::Description::SCALE ) ) at.scale = d->transform.scale;
		return at;
	}
	void gatherPlaced( uf::stl::vector<uf::record::Entry>& entries, size_t& complex ) {
		// (those the game took out: gone)
		for ( const auto& id : uf::record::goneOf( uf::scene::getCurrentScene() ) ) {
			uf::record::Entry entry;
			entry.id = id;
			entry.bytes = uf::record::gone();
			entries.emplace_back( std::move( entry ) );
		}
		for ( auto& [ id, entity ] : ::placedOf() ) {
			auto capture = uf::record::capture( *entity, ::madeAt( *entity ) );
			if ( capture.kind == uf::record::Kind::COMPLEX ) { ++complex; continue; }
			if ( capture.kind == uf::record::Kind::PRISTINE ) continue;
			uf::record::Entry entry;
			entry.id = id;
			entry.name = entity->getName();
			entry.bytes = std::move( capture.bytes );
			entries.emplace_back( std::move( entry ) );
		}
	}
	void placeRecords( ext::WorldRegionBehavior::Metadata& metadata, pod::Graph& graph, const uf::stl::vector<uf::record::Entry>& entries, size_t& toScene, size_t& toRecords, size_t& refused ) {
		uf::stl::vector<std::pair<uf::stl::string, uf::Object*>> placed;
		bool listed = false;
		for ( auto& entry : entries ) {
			// one of the scene's placed entities (its whole ID: a node's has none of a file's): given back now
			if ( entry.id.find( ':' ) != uf::stl::string::npos || entry.id.find( '#' ) != uf::stl::string::npos ) {
				if ( !listed ) { placed = ::placedOf(); listed = true; }
				uf::Object* entity = nullptr;
				for ( auto& [ id, e ] : placed ) if ( id == entry.id ) { entity = e; break; }
				// (one the game took out: out, and kept so)
				if ( uf::record::isGone( entry.bytes ) ) {
					if ( entity ) entity->queueDeletion();
					uf::record::mark( uf::scene::getCurrentScene(), entry.id );
					++toRecords;
					continue;
				}
				if ( !entity ) { ++refused; continue; }
				uf::record::apply( *entity, entry.bytes );
				uf::record::settle( *entity, entry.bytes );
				++toScene;
				continue;
			}
			// by its ID, wherever its node is now (an older file's: by its place, if its name is still there)
			const int32_t node = !entry.id.empty() ? uf::graph::nodeOf( graph, entry.id ) : entry.node;
			if ( node < 0 || node >= (int32_t) graph.nodes.size() || ( entry.id.empty() && graph.nodes[node].name != entry.name ) ) { ++refused; continue; }
			// one the game took out: out, and not made again
			if ( uf::record::isGone( entry.bytes ) ) {
				if ( graph.nodes[node].entity ) uf::graph::despawn( graph, node );
				graph.nodes[node].gone = true;
				metadata.records.erase( node ); metadata.waiting.erase( node );
				++toRecords;
				continue;
			}
			if ( graph.nodes[node].entity ) {
				auto& waiting = metadata.waiting[node];
				waiting.bytes = entry.bytes;
				waiting.since = uf::time::current;
				++toScene;
			} else {
				metadata.records[node] = entry.bytes;
				++toRecords;
			}
		}
	}

	// Where a graph's records are kept when no path is said
	// (by the URI it is placed by: the same whichever form of it is read)
	uf::stl::string savePathOf( const pod::Graph& graph ) {
		uf::stl::string name = graph.settings.placedUri.empty() ? graph.name : graph.settings.placedUri;
		for ( auto& c : name ) if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) || c == '.' || c == '-' ) ) c = '_';
		return "user://saves/" + name + ".records";
	}

	struct EntityProvider : uf::region::Provider {
		ext::WorldRegionBehavior::Metadata& metadata;
		explicit EntityProvider( ext::WorldRegionBehavior::Metadata& metadata ) : metadata( metadata ) {}
		void load( uf::region::Id id ) override {
			if ( id < metadata.removed.size() && metadata.removed[id] == 1 ) { metadata.removed[id] = 3; metadata.bringing.emplace_back( id, 0 ); return; }
			if ( id < metadata.removed.size() ) metadata.removed[id] = 0;
			metadata.entityStreamer.loaded( id );
		}
		void unload( uf::region::Id id ) override {
			// a region with an entity that can't be let go isn't retried until wanted again, its entities are frozen
			if ( auto* graph = graphOf( metadata ) ) {
				if ( metadata.removed.size() <= id ) metadata.removed.resize( metadata.regions.map.size(), 0 );
				if ( metadata.removed[id] == 0 ) { metadata.removed[id] = takeMembers( metadata, *graph, id ); ( metadata.removed[id] == 1 ? metadata.entityStats.taken : metadata.entityStats.refused ) += 1; }
			}
			metadata.entityStreamer.unloaded( id );
		}
	};

	// asks for the meshes of regions as they come, gives them up as they go
	struct GeometryProvider : uf::region::Provider {
		ext::WorldRegionBehavior::Metadata& metadata;
		explicit GeometryProvider( ext::WorldRegionBehavior::Metadata& metadata ) : metadata( metadata ) {}
		void load( uf::region::Id id ) override {
			auto* graph = graphOf( metadata );
			bool here = true;
			if ( graph ) for ( int32_t mesh : meshesOf( metadata, *graph, id ) ) {
				if ( uf::graph::requestMesh( *graph, mesh ) ) here = false;
				metadata.evictRetry.erase( mesh );
			}
			if ( here ) metadata.geometry.loaded( id );
		}
		void unload( uf::region::Id id ) override {
			if ( auto* graph = graphOf( metadata ) ) for ( int32_t mesh : meshesOf( metadata, *graph, id ) ) metadata.evictRetry.insert( mesh );
			metadata.geometry.unloaded( id );
		}
	};

	struct ActivityProvider : uf::region::Provider {
		ext::WorldRegionBehavior::Metadata& metadata;
		explicit ActivityProvider( ext::WorldRegionBehavior::Metadata& metadata ) : metadata( metadata ) {}
		void load( uf::region::Id id ) override {
			freezeMembers( metadata, id, false );
			metadata.activity.loaded( id );
		}
		void unload( uf::region::Id id ) override {
			freezeMembers( metadata, id, true );
			metadata.activity.unloaded( id );
		}
	};

	struct WorldProvider : uf::region::Provider {
		uf::Object& self;
		ext::WorldRegionBehavior::Metadata& metadata;
		WorldProvider( uf::Object& self, ext::WorldRegionBehavior::Metadata& metadata ) : self( self ), metadata( metadata ) {}

		void say( const char* hook, uf::region::Id id ) {
			uf::Serializer payload;
			payload["id"] = (int64_t) metadata.regions.map.at( id ).key;
			payload["node"] = metadata.regions.node[id];
			payload["members"] = (uint64_t) metadata.regions.members[id].size();
			this->queueHook( hook, payload );
			if ( metadata.settings.debug.log ) UF_MSG_DEBUG_IN( Scene, "{} {}", hook, metadata.regions.map.at( id ).key );
		}
		void load( uf::region::Id id ) override {
			++metadata.stats.loads;
			if ( metadata.settings.hide ) showMembers( metadata, id, true );
			metadata.streamer.loaded( id );
			say( "region:Resident", id );
		}
		void unload( uf::region::Id id ) override {
			++metadata.stats.unloads;
			if ( metadata.settings.hide ) showMembers( metadata, id, false );
			metadata.streamer.unloaded( id );
			say( "region:Released", id );
		}
	};

	// scores of a policy for regions within `limit` of `load`; `view` of them count as `load`
	void scoresOf( const ext::WorldRegionBehavior::Metadata& metadata, const Policy& policy, const pod::Vector3f& at, float load, float limit, uf::stl::vector<uf::region::Score>& out ) {
		uf::region::Viewpoint viewpoint; viewpoint.position = at;
		const auto& map = metadata.regions.map;
		const float slack = metadata.settings.slack;
		out.clear();
		if ( policy.hops ) { uf::region::scoreByHops( map, { viewpoint }, (uint32_t) std::ceil( limit ), out, slack ); return; }
		uf::stl::vector<uf::region::Score> one, merged;
		const bool together = !policy.alone();
		const float scale = together && metadata.settings.view > 0.0f ? load / metadata.settings.view : 1.0f;
		const auto add = [&]( float factor ) {
			uf::region::mergeScores( out, one, factor, merged );
			out = merged;
		};
		if ( policy.distance ) { uf::region::scoreByDistance( map, { viewpoint }, limit, one ); add( 1.0f ); }
		if ( policy.path ) { uf::region::scoreByPath( map, { viewpoint }, limit, one, slack ); add( 1.0f ); }
		if ( policy.view ) { uf::region::scoreByView( map, { viewpoint }, limit / scale, one, slack ); add( scale ); }
		if ( policy.pvs ) { uf::region::scoreByPvs( map, { viewpoint }, limit, one, slack ); add( 1.0f ); }
	}

	void look( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::WorldRegionBehavior::Metadata>();
		const Policy policy = ::policyFor( metadata, metadata.settings.policy );
		auto& settings = metadata.streamer.settings;
		settings.load = metadata.settings.load >= 0.0f ? metadata.settings.load : defaultLoad( policy );
		settings.keep = metadata.settings.keep >= 0.0f ? metadata.settings.keep : ( metadata.settings.load >= 0.0f ? keepFor( policy, settings.load ) : defaultKeep( policy ) );
		settings.maxLoads = metadata.settings.budget;

		const auto at = viewerOf( metadata );
		uf::stl::vector<uf::region::Score> scores;
		scoresOf( metadata, policy, at, settings.load, std::max( settings.keep, settings.load ), scores );
		WorldProvider provider( self, metadata );
		auto plan = metadata.streamer.update( scores, provider );
		metadata.pending = plan.more;
		metadata.lastAt = at;
		metadata.viewer = metadata.regions.map.locate( at, metadata.settings.slack );

		// hidden until resident
		if ( metadata.settings.hide ) for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
			const auto state = metadata.streamer.state( id );
			if ( state == uf::region::Streamer::UNLOADED || state == uf::region::Streamer::UNLOADING ) showMembers( metadata, id, false );
		}

		// meshes' ring: wider than the draws' (half as far again, a portal more) unless said; asked for as it comes in, given up when past it and hidden
		if ( metadata.settings.evict ) if ( auto* graph = graphOf( metadata ) ) {
			const bool own = !metadata.settings.geometry.policy.empty();
			const Policy ring = own ? ::policyFor( metadata, metadata.settings.geometry.policy ) : policy;
			auto& here = metadata.geometry.settings;
			here.load = metadata.settings.geometry.load >= 0.0f ? metadata.settings.geometry.load : ( own ? defaultLoad( ring ) : ( policy.hops ? settings.load + 1.0f : settings.load * 1.5f ) );
			here.keep = metadata.settings.geometry.keep >= 0.0f ? metadata.settings.geometry.keep : ( metadata.settings.geometry.load >= 0.0f ? keepFor( ring, here.load ) : ( own ? defaultKeep( ring ) : ( policy.hops ? settings.keep + 1.0f : settings.keep * 1.5f ) ) );
			here.maxLoads = 0;
			uf::stl::vector<uf::region::Score> wide;
			scoresOf( metadata, ring, at, here.load, std::max( here.keep, here.load ), wide );
			GeometryProvider provider( metadata );
			metadata.geometry.update( wide, provider );
			bool loading = uf::graph::loadingMeshes( uf::graph::getStorage( *graph ) ) > 0;
			for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				if ( metadata.geometry.state( id ) != uf::region::Streamer::LOADING ) continue;
				bool all = true;
				for ( int32_t mesh : meshesOf( metadata, *graph, id ) ) if ( uf::graph::meshState( *graph, mesh ) != uf::graph::MESH_RESIDENT ) { all = false; break; }
				if ( all ) metadata.geometry.loaded( id ); else loading = true;
			}
			if ( loading ) uf::graph::reload( *graph );
			// the meshes that are to be given up, which are when nothing shows what they draw
			for ( auto it = metadata.evictRetry.begin(); it != metadata.evictRetry.end(); ) {
				uf::stl::string why;
				if ( uf::graph::canEvictMesh( *graph, *it, &why ) ) { uf::graph::evictMesh( *graph, *it ); it = metadata.evictRetry.erase( it ); }
				else if ( why == "shown" || why == "physics busy" ) ++it;
				else it = metadata.evictRetry.erase( it ); // it cannot be, or is not here
			}
		}

		bool worldMissing = false, entitiesComing = false;
		if ( metadata.settings.stream ) if ( auto* graph = graphOf( metadata ) ) {
			if ( uf::graph::worldDrawCount( *graph ) != metadata.drawCount ) buildDraws( metadata, *graph );
			if ( metadata.drawCount == 0 && !metadata.warnedStream && metadata.built ) {
				metadata.warnedStream = true;
				const char* why = graph->settings.stream.world < 0 ? "it has no world mesh (a worldspawn's) whose draws it gives up" : "its world mesh has no cache to be read from again (it was imported from its source), so none of its draws can be given up";
				if ( metadata.settings.streaming == ext::WorldRegionBehavior::Streaming::AUTO ) { UF_MSG_DEBUG_IN( Scene, "Regions: `stream` has no effect on {}: {}", graph->name, why ); } // (every scene's, where the renderer streams)
				else { UF_MSG_WARNING( "Regions: `stream` has no effect on {}: {}", graph->name, why ); }
			}
			if ( metadata.drawCount > 0 ) {
				const bool own = !metadata.settings.world.policy.empty();
				const Policy ring = own ? ::policyFor( metadata, metadata.settings.world.policy ) : policy;
				auto& here = metadata.worldStreamer.settings;
				here.load = metadata.settings.world.load >= 0.0f ? metadata.settings.world.load : ( own ? defaultLoad( ring ) : ( policy.hops ? settings.load + 1.0f : settings.load * 1.5f ) );
				here.keep = metadata.settings.world.keep >= 0.0f ? metadata.settings.world.keep : ( metadata.settings.world.load >= 0.0f ? keepFor( ring, here.load ) : ( own ? defaultKeep( ring ) : ( policy.hops ? settings.keep + 1.0f : settings.keep * 1.5f ) ) );
				here.maxLoads = 0;
				const float limit = std::max( here.keep, here.load );
				uf::stl::vector<uf::region::Score> drawScores;
				if ( metadata.regions.map.size() > 0 && ( ring.hops || ring.path || ring.view ) ) {
					uf::stl::vector<uf::region::Score> rooms;
					scoresOf( metadata, ring, at, here.load, limit, rooms );
					uf::region::scoreByOverlap( metadata.regions.map.size(), metadata.drawRooms, rooms, drawScores );
					for ( size_t draw = 0; draw < metadata.drawRooms.size(); ++draw ) if ( metadata.drawRooms[draw].empty() ) drawScores.push_back( { (uf::region::Id) draw, 0.0f } );
				} else {
					uf::region::Viewpoint viewpoint; viewpoint.position = at;
					uf::region::scoreByDistance( metadata.drawMap, { viewpoint }, limit, drawScores );
				}
				DrawProvider provider( metadata );
				metadata.worldStreamer.update( drawScores, provider );
				// level of each draw in memory (0 whole), by distance, never coarser where bodies move on it
				uf::stl::vector<float> by( metadata.drawCount, std::numeric_limits<float>::max() );
				for ( auto& score : drawScores ) by[score.id] = score.value;
				const float whole = metadata.settings.freeze ? metadata.activity.settings.load : 0.0f;
				uf::stl::vector<int8_t> levels( metadata.drawCount, -1 );
				for ( size_t draw = 0; draw < levels.size(); ++draw ) {
					const auto state = metadata.worldStreamer.state( (uf::region::Id) draw );
					if ( state != uf::region::Streamer::RESIDENT && state != uf::region::Streamer::LOADING ) continue;
					const int level = metadata.settings.world.lod ? uf::region::levelByDistance( by[draw], here.load, whole, draw < metadata.drawLevels.size() ? metadata.drawLevels[draw] : -1 ) : 0;
					levels[draw] = (int8_t) level;
				}
				metadata.drawLevels = levels;
				uf::graph::setWorldDraws( *graph, levels );
			#if !UF_ENV_DREAMCAST
				uf::gi::follow( *graph, at );
			#endif
				if ( !uf::graph::worldDrawsApplied( *graph ) ) uf::graph::reload( *graph );
				worldMissing = metadata.settings.world.arrival > 0.0f && missingNear( metadata, *graph, at, metadata.settings.world.arrival ) > 0;
			}
		}

		// entities' ring, wider than the draws' (half as far again unless said): past it they are taken out and remade on the way in
		if ( metadata.settings.despawn ) if ( auto* graph = graphOf( metadata ) ) {
			const auto before = metadata.entityStats;
			if ( metadata.baselines.empty() ) takeBaselines( metadata, *graph );
			if ( metadata.removed.size() < metadata.regions.map.size() ) metadata.removed.resize( metadata.regions.map.size(), 0 );
			const bool own = !metadata.settings.entities.policy.empty();
			const Policy ring = own ? ::policyFor( metadata, metadata.settings.entities.policy ) : policy;
			auto& here = metadata.entityStreamer.settings;
			here.load = metadata.settings.entities.load >= 0.0f ? metadata.settings.entities.load : ( own ? defaultLoad( ring ) : ( policy.hops ? settings.load + 1.0f : settings.load * 1.5f ) );
			here.keep = metadata.settings.entities.keep >= 0.0f ? metadata.settings.entities.keep : ( metadata.settings.entities.load >= 0.0f ? keepFor( ring, here.load ) : ( own ? defaultKeep( ring ) : ( policy.hops ? settings.keep + 1.0f : settings.keep * 1.5f ) ) );
			here.maxLoads = metadata.settings.entities.budget;
			uf::stl::vector<uf::region::Score> far;
			scoresOf( metadata, ring, at, here.load, std::max( here.keep, here.load ), far );
			EntityProvider provider( metadata );
			auto plan = metadata.entityStreamer.update( far, provider );
			metadata.pending = metadata.pending || plan.more;
			uf::stl::vector<uint8_t> wanted( metadata.regions.map.size(), 0 );
			for ( auto& score : far ) if ( score.id < wanted.size() && score.value <= here.load ) wanted[score.id] = 1;
			for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				const auto state = metadata.entityStreamer.state( id );
				if ( ( state == uf::region::Streamer::UNLOADED || state == uf::region::Streamer::UNLOADING ) && metadata.removed[id] == 0 && !wanted[id] ) provider.unload( id );
			}
			if ( !metadata.bringing.empty() ) {
				const auto began = std::chrono::steady_clock::now();
				const auto deadline = metadata.settings.entities.ms > 0.0f ? began + std::chrono::duration_cast<std::chrono::steady_clock::duration>( std::chrono::duration<double, std::milli>( metadata.settings.entities.ms ) ) : std::chrono::steady_clock::time_point::max();
				size_t budget = std::max<uint32_t>( 1, metadata.settings.entities.nodes );
				for ( auto it = metadata.bringing.begin(); it != metadata.bringing.end() && budget > 0; ) {
					if ( bringMembers( metadata, *graph, it->first, it->second, budget, deadline ) ) {
						metadata.removed[it->first] = 0; ++metadata.entityStats.brought;
						metadata.entityStreamer.loaded( it->first );
						it = metadata.bringing.erase( it );
					} else ++it;
				}
				const double took = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - began ).count();
				metadata.entityStats.worst = std::max( metadata.entityStats.worst, took ); metadata.entityStats.total += took;
				metadata.pending = metadata.pending || !metadata.bringing.empty();
			}
			for ( auto& coming : metadata.bringing ) if ( metadata.settings.world.arrival > 0.0f && metadata.regions.map.at( coming.first ).bounds.distance( at ) <= metadata.settings.world.arrival ) entitiesComing = true;
			giveRecords( metadata, *graph );
			if ( metadata.settings.debug.log && ( metadata.entityStats.taken != before.taken || metadata.entityStats.refused != before.refused || metadata.entityStats.brought != before.brought || metadata.entityStats.made != before.made ) ) {
				UF_MSG_DEBUG_IN( Scene, "Regions: entities: took {} regions ({} not let go of), brought {} ({} nodes made, {} coming)", metadata.entityStats.taken - before.taken, metadata.entityStats.refused - before.refused, metadata.entityStats.brought - before.brought, metadata.entityStats.made - before.made, metadata.bringing.size() );
			}
		}

		if ( !metadata.settings.despawn && !metadata.waiting.empty() ) if ( auto* graph = graphOf( metadata ) ) giveRecords( metadata, *graph );

		// viewer is held until what is wanted has come, or a while has passed
		bool held = worldMissing || entitiesComing;
		if ( !held ) metadata.holdGaveUp = false; // what is wanted has come
		else if ( metadata.holdGaveUp ) held = false;
		else if ( metadata.holdUid != 0 && uf::time::current - metadata.holdSince > 4.0 ) {
			UF_MSG_WARNING( "Regions: what is around the viewer has not come in 4 s: it is let go" );
			metadata.holdGaveUp = true;
			held = false;
		}
		if ( metadata.settings.debug.log && ( worldMissing || entitiesComing || metadata.holdUid != 0 ) ) UF_MSG_DEBUG_IN( Scene, "Regions: world missing {} entities coming {} held {} (was {})", worldMissing, entitiesComing, held, metadata.holdUid != 0 );
		holdViewer( metadata, held );
		if ( metadata.holdUid != 0 ) metadata.pending = true;

		if ( metadata.settings.freeze ) {
			const bool own = !metadata.settings.activity.policy.empty();
			const Policy ring = own ? ::policyFor( metadata, metadata.settings.activity.policy ) : policy;
			auto& alive = metadata.activity.settings;
			alive.load = metadata.settings.activity.load >= 0.0f ? metadata.settings.activity.load : ( own ? defaultLoad( ring ) : settings.load );
			alive.keep = metadata.settings.activity.keep >= 0.0f ? metadata.settings.activity.keep : ( metadata.settings.activity.load >= 0.0f ? keepFor( ring, alive.load ) : ( own ? defaultKeep( ring ) : settings.keep ) );
			alive.maxLoads = 0;
			uf::stl::vector<uf::region::Score> mine;
			if ( own || alive.load != settings.load || alive.keep != settings.keep ) scoresOf( metadata, ring, at, alive.load, std::max( alive.keep, alive.load ), mine );
			ActivityProvider provider( metadata );
			metadata.activity.update( mine.empty() && !own && alive.load == settings.load && alive.keep == settings.keep ? scores : mine, provider );
			for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				const auto state = metadata.activity.state( id );
				if ( state == uf::region::Streamer::UNLOADED || state == uf::region::Streamer::UNLOADING ) freezeMembers( metadata, id, true );
			}
		}
	}

	void drawRegions( const ext::WorldRegionBehavior::Metadata& metadata ) {
		pod::Vector3f offset = {};
		if ( auto* host = uf::Entity::find( metadata.host ); host && host->hasComponent<pod::Transform<>>() ) offset = uf::transform::flatten( host->getComponent<pod::Transform<>>() ).position;
		auto box = [&]( const uf::region::Bounds& bounds, const pod::Vector4f& color ) {
			if ( !bounds.valid ) return;
			const pod::Vector3f lo = bounds.lo + offset, hi = bounds.hi + offset;
			const pod::Vector3f c[8] = { { lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z }, { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z } };
			static const int edges[12][2] = { {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7} };
			for ( auto& e : edges ) uf::debug::drawLine( c[e[0]], c[e[1]], color );
		};
		for ( auto id : metadata.streamer.active() ) {
			const bool here = id == metadata.viewer;
			box( metadata.regions.map.at( id ).bounds, here ? pod::Vector4f{ 1, 1, 0, 1 } : pod::Vector4f{ 0, 1, 0, 1 } );
			// the portals that the viewer's room has: where it can go on from
			if ( here ) for ( auto& point : metadata.regions.map.portals( id ) ) uf::debug::drawLine( point + offset, point + offset + pod::Vector3f{ 0, 2, 0 }, pod::Vector4f{ 0, 1, 1, 1 } );
		}
	}

	uf::stl::string describe( ext::WorldRegionBehavior::Metadata& metadata, const uf::stl::vector<uf::stl::string>& arguments ) {
		std::ostringstream out;
		auto keys = [&]( const uf::stl::vector<uf::region::Score>& scores ) {
			uf::stl::vector<uint64_t> list;
			for ( auto& score : scores ) list.push_back( metadata.regions.map.at( score.id ).key );
			std::sort( list.begin(), list.end() );
			for ( auto key : list ) out << " " << key;
		};
		if ( !arguments.empty() && arguments[0] == "kept" ) {
			// `regions kept`: what of the properties of the scene's entities a record of them would keep (what is not what they were made with), by name
			uf::stl::map<uf::stl::string, std::pair<size_t, uf::stl::string>> names;
			size_t entities = 0, keeping = 0;
			uf::scene::getCurrentScene().process( [&]( uf::Entity* entity ) {
				++entities;
				const auto changed = uf::record::changedOf( entity->as<uf::Object>() );
				keeping += !changed.empty();
				for ( const auto& name : changed ) { auto& seen = names[name]; if ( !seen.first++ ) seen.second = entity->getName(); }
			});
			uf::stl::string out = FMT_FORMAT( "kept entities={} of={}", keeping, entities );
			for ( const auto& [ name, seen ] : names ) out += FMT_FORMAT( "\n  {} ({}: {})", name, seen.first, seen.second );
			return out;
		}
		if ( !metadata.built ) return "no regions: no graph in the scene has any";
		const auto at = viewerOf( metadata );
		const auto viewer = metadata.regions.map.locate( at, metadata.settings.slack );
		if ( !arguments.empty() && arguments[0] == "compare" ) {
			// policies at the viewer: `regions compare 40 3 60 15` (path and distance in metres, hops, view, path+view weight)
			const float metres = arguments.size() > 1 ? number( arguments[1] ) : 40.0f;
			const float portals = arguments.size() > 2 ? number( arguments[2] ) : 2.0f;
			const float seen = arguments.size() > 3 ? number( arguments[3] ) : 40.0f;
			const float walked = arguments.size() > 4 ? number( arguments[4] ) : 15.0f;
			out << "viewer=" << ( viewer == uf::region::NONE ? -1 : (long long) metadata.regions.map.at( viewer ).key ) << "\n";
			uf::stl::vector<uf::region::Score> scores;
			Policy distance; distance.distance = true; scoresOf( metadata, distance, at, metres, metres, scores ); out << "distance=" << scores.size() << ":"; keys( scores ); out << "\n";
			Policy hops; hops.hops = true; scoresOf( metadata, hops, at, portals, portals, scores ); out << "hops=" << scores.size() << ":"; keys( scores ); out << "\n";
			Policy path; path.path = true; scoresOf( metadata, path, at, metres, metres, scores ); out << "path=" << scores.size() << ":"; keys( scores ); out << "\n";
			Policy view; view.view = true; scoresOf( metadata, view, at, seen, seen, scores ); out << "view=" << scores.size() << ":"; keys( scores ); out << "\n";
			Policy pvs; pvs.pvs = true; scoresOf( metadata, pvs, at, seen, seen, scores ); out << "pvs=" << scores.size() << ":"; keys( scores ); out << "\n";
			Policy both; both.path = true; both.view = true;
			auto saved = metadata.settings.view; metadata.settings.view = seen;
			scoresOf( metadata, both, at, walked, walked, scores ); out << "pathview=" << scores.size() << ":"; keys( scores ); out << "\n";
			metadata.settings.view = saved;
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "truth" ) {
			// `regions truth [rays] [range]`: rays all round against the static world, regions of any hit
			auto& scene = uf::scene::getCurrentScene();
			if ( !scene.hasComponent<pod::World>() ) return "no physics world";
			const auto& world = scene.getComponent<pod::World>();
			auto& controller = scene.getController();
			const pod::PhysicsBody* self = controller.hasComponent<pod::PhysicsBody>() ? &controller.getComponent<pod::PhysicsBody>() : NULL;
			const int rays = arguments.size() > 1 ? (int) number( arguments[1] ) : 2000;
			const float range = arguments.size() > 2 ? number( arguments[2] ) : 40.0f;
			uf::stl::vector<uf::region::Score> seen;
			uf::stl::vector<char> marked( metadata.regions.map.size(), 0 );
			size_t blocked = 0;
			for ( int i = 0; i < rays; ++i ) {
				// spiral of equal areas over the sphere
				const float y = 1.0f - 2.0f * ( i + 0.5f ) / rays, ring = std::sqrt( std::max( 0.0f, 1.0f - y * y ) ), angle = 2.399963f * i;
				const pod::Vector3f direction = { std::cos( angle ) * ring, y, std::sin( angle ) * ring };
				const auto hit = uf::physics::rayCast( pod::Ray{ at, direction }, world, self, range, pod::Collider::CATEGORY_STATIC );
				const float length = hit.hit ? std::min( hit.contact.penetration, range ) : range;
				blocked += hit.hit;
				for ( float d = 0.0f; d <= length + 0.25f; d += 0.5f ) {
					const auto id = metadata.regions.map.locate( at + direction * std::min( d, length ), 0.0f );
					if ( id != uf::region::NONE && !marked[id] ) { marked[id] = 1; seen.push_back( { id, 0.0f } ); }
				}
			}
			out << "rays=" << rays << " blocked=" << blocked << "\n" << "truth=" << seen.size() << ":"; keys( seen ); out << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "evict" ) {
			// `regions evict on|off`: the data of far meshes is given up (on); off asks for all that was
			metadata.settings.evict = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.evict;
			size_t asked = 0;
			if ( !metadata.settings.evict ) if ( auto* graph = graphOf( metadata ) ) {
				for ( int32_t mesh = 0; mesh < (int32_t) graph->meshes.size(); ++mesh ) asked += uf::graph::requestMesh( *graph, mesh );
				uf::graph::reload( *graph );
				metadata.evictRetry.clear();
			}
			metadata.checkTime = 0.0;
			return std::string( "evict=" ) + ( metadata.settings.evict ? "on" : "off" ) + " asked=" + std::to_string( asked );
		}
		if ( !arguments.empty() && arguments[0] == "geometry" ) {
			// `regions geometry <policy|same> [load] [keep]`: the ring that the meshes are in memory in
			metadata.settings.geometry.policy = arguments.size() > 1 && arguments[1] != "same" ? arguments[1] : "";
			metadata.settings.geometry.load = arguments.size() > 2 ? number( arguments[2] ) : -1.0f;
			metadata.settings.geometry.keep = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
			metadata.checkTime = 0.0;
			return "geometry=" + ( metadata.settings.geometry.policy.empty() ? uf::stl::string( "same" ) : metadata.settings.geometry.policy );
		}
		if ( !arguments.empty() && arguments[0] == "freeze" ) {
			// `regions freeze on|off`: freeze entities of non-resident regions, or thaw all
			metadata.settings.freeze = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.freeze;
			size_t changed = 0;
			if ( !metadata.settings.freeze ) for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) changed += freezeMembers( metadata, id, false );
			metadata.checkTime = 0.0;
			return std::string( "freeze=" ) + ( metadata.settings.freeze ? "on" : "off" ) + " thawed=" + std::to_string( changed );
		}
		if ( !arguments.empty() && arguments[0] == "activity" ) {
			// `regions activity <policy|same> [load] [keep]`: the ring that the entities are alive in
			metadata.settings.activity.policy = arguments.size() > 1 && arguments[1] != "same" ? arguments[1] : "";
			metadata.settings.activity.load = arguments.size() > 2 ? number( arguments[2] ) : -1.0f;
			metadata.settings.activity.keep = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
			metadata.checkTime = 0.0;
			return "activity=" + ( metadata.settings.activity.policy.empty() ? uf::stl::string( "same" ) : metadata.settings.activity.policy );
		}
		if ( !arguments.empty() && arguments[0] == "stream" ) {
			// `regions stream on|off`: draws are in memory as the ring says, or all of them
			metadata.settings.stream = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.stream;
			metadata.settings.streaming = metadata.settings.stream ? ext::WorldRegionBehavior::Streaming::ON : ext::WorldRegionBehavior::Streaming::OFF;
			size_t resident = 0;
			if ( !metadata.settings.stream ) if ( auto* graph = graphOf( metadata ) ) {
				const size_t count = uf::graph::worldDrawCount( *graph );
				uf::graph::setWorldDraws( *graph, uf::stl::vector<int8_t>( count, 0 ) );
				uf::graph::reload( *graph );
				resident = count;
			}
			metadata.worldStreamer = uf::region::Streamer();
			holdViewer( metadata, false );
			metadata.checkTime = 0.0;
			return std::string( "stream=" ) + ( metadata.settings.stream ? "on" : "off" ) + " asked=" + std::to_string( resident );
		}
		if ( !arguments.empty() && ( arguments[0] == "despawn" || arguments[0] == "spawn" ) ) {
			// `regions despawn|spawn <room|all>`: as its streaming does (what is not as it was made kept in a record and given back as it comes again; a region
			// one of whose entities can't say what it holds kept)
			auto* graph = graphOf( metadata );
			if ( !graph || arguments.size() < 2 ) return "usage: regions despawn|spawn <region key|all>";
			const bool gone = arguments[0] == "despawn";
			if ( metadata.baselines.empty() ) takeBaselines( metadata, *graph );
			const auto here = [&]{ size_t n = 0; for ( const auto& node : graph->nodes ) n += node.entity != NULL; return n; };
			const size_t before = here();
			size_t nodes = 0, kept = 0;
			auto each = [&]( uf::region::Id id ) {
				nodes += metadata.regions.members[id].size();
				if ( gone ) { kept += takeMembers( metadata, *graph, id ) != 1; return; }
				size_t cursor = 0, budget = std::numeric_limits<size_t>::max();
				bringMembers( metadata, *graph, id, cursor, budget, std::chrono::steady_clock::time_point::max() );
			};
			if ( arguments[1] == "all" ) { for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) each( id ); }
			else {
				const auto id = metadata.regions.map.find( (uint64_t) std::strtoull( arguments[1].c_str(), NULL, 10 ) );
				if ( id == uf::region::NONE ) return "no such region";
				each( id );
			}
			auto& storage = uf::graph::getStorage( *graph );
			const size_t after = here();
			const size_t entities = gone ? before - std::min( before, after ) : after - std::min( after, before );
			return arguments[0] + "ed nodes=" + std::to_string( nodes ) + " entities=" + std::to_string( entities ) + ( gone ? " regions_kept=" + std::to_string( kept ) : uf::stl::string() ) + " objects_live=" + std::to_string( storage.entities.live() ) + " object_places=" + std::to_string( storage.entities.keys.size() ) + "\n";
		}
		if ( !arguments.empty() && ( arguments[0] == "save" || arguments[0] == "load" ) ) {
			// `regions save|load [path]`: records of the regions' entities in a file (uf/engine/record/archive.h), given back once their scripts have run
			auto* graph = graphOf( metadata );
			if ( !graph ) return "no graph";
			const uf::stl::string path = arguments.size() > 1 ? arguments[1] : savePathOf( *graph );
			if ( arguments[0] == "save" ) {
				size_t complex = 0;
				auto entries = gatherRecords( metadata, *graph, complex );
				::gatherPlaced( entries, complex );
				const auto data = uf::record::archive( graph->settings.placedUri.empty() ? graph->name : graph->settings.placedUri, entries );
				uf::io::mkdir( uf::io::directory( path ) );
				if ( uf::io::write( path, data ) != data.size() ) return "could not write " + path;
				return "saved records=" + std::to_string( entries.size() ) + " bytes=" + std::to_string( data.size() ) + " not_said=" + std::to_string( complex ) + " to " + path;
			}
			uf::stl::vector<uint8_t> data;
			if ( !uf::io::readAsBuffer( data, path ) || data.empty() ) return "could not read " + path;
			uf::stl::vector<uf::record::Entry> entries;
			uf::stl::string why;
			if ( !uf::record::unarchive( data, graph->settings.placedUri.empty() ? graph->name : graph->settings.placedUri, entries, &why, graph->name ) ) return path + " is not usable: " + why;
			size_t toScene = 0, toRecords = 0, refused = 0;
			placeRecords( metadata, *graph, entries, toScene, toRecords, refused );
			metadata.pending = true;
			return "loaded records=" + std::to_string( entries.size() ) + " to_entities_in_scene=" + std::to_string( toScene ) + " kept_for_entities_out=" + std::to_string( toRecords ) + " refused=" + std::to_string( refused ) + " from " + path;
		}
		if ( !arguments.empty() && arguments[0] == "rebuild" ) {
			// `regions rebuild`: rebind everything and lay the draws out again, a diagnostic
			if ( auto* graph = graphOf( metadata ) ) uf::graph::getStorage( *graph ).stale = true;
			uf::renderer::states::rebuild = true;
			return "rebuild asked";
		}
		if ( !arguments.empty() && arguments[0] == "memory" ) {
			// `regions memory [metres]`: what eviction could give back, in MiB
			auto* graph = graphOf( metadata );
			if ( !graph ) return "no graph";
			auto& storage = uf::graph::getStorage( *graph );
			if ( arguments.size() > 1 && arguments[1] == "images" ) {
				std::ostringstream list;
				size_t place = 0;
				for ( auto& key : storage.images.keys ) {
					auto found = storage.images.map.find( key );
					if ( found == storage.images.map.end() ) continue;
					auto& image = found->second;
					const auto size = image.data.getDimensions();
					list << place++ << " kind=" << (int) image.kind << " texture=" << image.texture << " detail=" << (int) image.detail << " " << size.x << "x" << size.y << " " << key << "\n";
				}
				return list.str();
			}
			auto mib = []( size_t bytes ) { std::ostringstream s; s << std::fixed << std::setprecision( 2 ) << bytes / 1048576.0; return s.str(); };
			size_t meshBytes = 0, bvhBytes = 0, worldBvh = 0, worldVertex = 0, worldIndex = 0, triangles = 0, resident = 0;
			const int32_t world = graph->settings.stream.world;
			const int32_t worldMesh = 0 <= world && world < (int32_t) graph->nodes.size() ? graph->nodes[world].mesh : -1;
			auto bvhSize = []( const pod::BVH& bvh ) { return bvh.indices.size() * sizeof( pod::BVH::index_t ) + bvh.nodes.size() * sizeof( pod::BVH::Node ) + bvh.flatNodes.size() * sizeof( pod::BVH::FlatNode ) + bvh.bounds.size() * sizeof( pod::AABB ) + bvh.qBounds.size() * sizeof( pod::qAABB ); };
			for ( int32_t i = 0; i < (int32_t) graph->meshes.size(); ++i ) {
				auto found = storage.meshes.map.find( graph->meshes[i] );
				if ( found != storage.meshes.map.end() ) {
					size_t bytes = 0;
					for ( auto& buffer : found->second.buffers ) bytes += buffer.size();
					meshBytes += bytes;
					if ( i == worldMesh ) {
						auto& mesh = found->second;
						for ( auto& attribute : mesh.vertex.attributes ) if ( attribute.buffer < mesh.buffers.size() ) worldVertex += mesh.buffers[attribute.buffer].size();
						for ( auto& attribute : mesh.index.attributes ) if ( attribute.buffer < mesh.buffers.size() ) worldIndex += mesh.buffers[attribute.buffer].size();
						if ( i < (int32_t) graph->primitives.size() ) {
							auto drawn = storage.primitives.map.find( graph->primitives[i] );
							if ( drawn != storage.primitives.map.end() ) for ( auto& primitive : drawn->second ) { triangles += primitive.lod.levels[0].indices; resident += primitive.drawCommand.indices; }
						}
					}
				}
				auto bvh = storage.bvhs.map.find( graph->meshes[i] );
				if ( bvh != storage.bvhs.map.end() ) { const size_t bytes = bvhSize( bvh->second ); bvhBytes += bytes; if ( i == worldMesh ) worldBvh = bytes; }
			}
			uf::stl::unordered_set<uf::stl::string> names( graph->images.begin(), graph->images.end() );
			const size_t count = names.size();
			uf::stl::unordered_map<uf::stl::string, uint8_t> state;
			const auto slots = uf::graph::textureSlots( storage );
			auto touch = [&]( int32_t place, bool visible, bool cube ) {
				const auto key = uf::graph::imageOf( storage, slots, place, cube );
				if ( key.empty() ) return;
				auto& s = state[key];
				if ( visible ) s = 2; else if ( s == 0 ) s = 1;
			};
			const bool ring = arguments.size() > 1;
			const float metres = ring ? number( arguments[1] ) : 0.0f;
			pod::Vector3f local = at;
			if ( ring && 0 <= world && world < (int32_t) graph->nodes.size() ) local = uf::matrix::multiply( uf::matrix::inverse( uf::transform::model( graph->nodes[world].transform ) ), at, 1.0f );
			size_t outDraws = 0, worldDraws = 0;
			for ( auto& node : graph->nodes ) {
				if ( node.mesh < 0 || node.mesh >= (int32_t) graph->primitives.size() ) continue;
				auto drawn = storage.primitives.map.find( graph->primitives[node.mesh] );
				if ( drawn == storage.primitives.map.end() ) continue;
				for ( auto& primitive : drawn->second ) {
					bool visible = primitive.drawCommand.instances > 0 && primitive.drawCommand.indices > 0;
					if ( ring && node.mesh == worldMesh ) {
						const auto& b = primitive.instance.bounds;
						const float dx = std::max( std::max( b.min.x - local.x, local.x - b.max.x ), 0.0f ), dy = std::max( std::max( b.min.y - local.y, local.y - b.max.y ), 0.0f ), dz = std::max( std::max( b.min.z - local.z, local.z - b.max.z ), 0.0f );
						visible = b.min.x > b.max.x || std::sqrt( dx * dx + dy * dy + dz * dz ) <= metres; // a draw that has no box is kept
						++worldDraws; outDraws += visible ? 0 : 1;
					}
					touch( primitive.instance.lightmapID, visible, false ); touch( primitive.instance.cubemapID, visible, true );
					const auto id = primitive.instance.materialID;
					if ( id < 0 || id >= (int32_t) storage.materials.keys.size() ) continue;
					auto material = storage.materials.map.find( storage.materials.keys[id] );
					if ( material == storage.materials.map.end() ) continue;
					for ( int32_t texture : { material->second.indexAlbedo, material->second.indexNormal, material->second.indexEmissive, material->second.indexOcclusion, material->second.indexMetallicRoughness, material->second.indexTransmission } ) touch( texture, visible, false );
					touch( material->second.indexCubemap, visible, true );
				}
			}
			size_t cpu = 0, gpu = 0, onlyOut = 0, onlyOutCpu = 0, onlyOutGpu = 0, aliased = 0, resident2D = 0, missing = 0;
			uf::stl::string missingNames;
			for ( auto& key : names ) {
				auto image = storage.images.map.find( key );
				if ( image == storage.images.map.end() ) continue;
				const auto found = state.find( key );
				const uint8_t use = found == state.end() ? 0 : found->second;
				const size_t pixels = image->second.data.getPixels().size();
				// (on the GPU: its pixels at the detail it was made at, a third more for its mips; the empty one of its kind while it has none)
				const bool resident = image->second.texture != 0;
				size_t onGpu = 0;
				if ( resident ) { const auto size = image->second.data.getDimensions(); onGpu = ( (size_t) size.x * size.y * 4 >> ( 2 * image->second.detail ) ); onGpu += onGpu / 3; ++resident2D; }
				else ++aliased;
				cpu += pixels; gpu += onGpu;
				if ( use == 2 && !resident ) { ++missing; if ( missingNames.size() < 240 ) missingNames += " " + key; }
				if ( use == 1 ) { ++onlyOut; onlyOutCpu += pixels; onlyOutGpu += onGpu; }
			}
			std::ostringstream out;
			if ( ring ) out << "ring " << metres << " m: " << outDraws << " of " << worldDraws << " world draws are out\n";
			out << "meshes: " << graph->meshes.size() << " buffers " << mib( meshBytes ) << " MiB | world mesh: vertex " << mib( worldVertex ) << " index " << mib( worldIndex ) << " | its draws' triangles resident " << resident << " of " << triangles
				<< " (" << ( triangles ? 100.0 * resident / triangles : 100.0 ) << "%) = about " << mib( (size_t) ( ( worldVertex + worldIndex ) * ( triangles ? (double) resident / triangles : 1.0 ) ) ) << " MiB of it needed now\n";
			out << "texture streaming: enabled=" << graph->settings.stream.enabled << " textures=" << graph->settings.stream.textures << " every=" << graph->settings.stream.every << " s, hash=" << ( graph->settings.stream.hash != 0 ) << "\n";
			{
				size_t drawn = 0, whole = 0;
				for ( int32_t i = 0; i < (int32_t) graph->meshes.size() && i < (int32_t) graph->primitives.size(); ++i ) {
					if ( i == worldMesh ) continue;
					auto prims = storage.primitives.map.find( graph->primitives[i] ); auto rows = storage.instances.map.find( graph->primitives[i] );
					if ( prims == storage.primitives.map.end() || rows == storage.instances.map.end() || prims->second.empty() ) continue;
					const size_t each = rows->second.size() / prims->second.size();
					for ( auto& primitive : prims->second ) { drawn += primitive.drawCommand.indices / 3 * each; whole += primitive.lod.levels[0].indices / 3 * each; }
				}
				out << "props: triangles " << drawn << " of " << whole << " at level 0\n";
			}
			out << "bvh: " << mib( bvhBytes ) << " MiB, the world mesh's " << mib( worldBvh ) << "\n";
			if ( missing > 0 ) out << "MISSING: " << missing << " images that a draw that is drawn uses are not on the GPU:" << missingNames << "\n";
			out << "images: " << count << " (" << resident2D << " on the GPU, " << aliased << " the empty one) cpu " << mib( cpu ) << " MiB gpu about " << mib( gpu ) << " MiB | used only by draws that are out: " << onlyOut << " images, cpu " << mib( onlyOutCpu ) << " MiB gpu about " << mib( onlyOutGpu ) << " MiB\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "members" ) {
			// `regions members`: behavior sets of the region nodes' entities
			auto* graph = graphOf( metadata );
			if ( !graph ) return "no graph";
			uf::stl::map<uf::stl::string, size_t> sets, namesBy;
			size_t entities = 0, withBody = 0, withGraphic = 0, withLights = 0;
			for ( auto& list : metadata.regions.members ) for ( int32_t node : list ) {
				if ( node >= (int32_t) graph->nodes.size() || !graph->nodes[node].entity ) continue;
				auto& entity = *graph->nodes[node].entity;
				++entities;
				uf::stl::string set;
				for ( auto& behavior : entity.getBehaviors() ) { const auto name = behavior.type.name(); const uf::stl::string full( name.begin(), name.end() ); set += full.substr( 0, full.find( "::Metadata" ) ) + " "; }
				++sets[set];
				withBody += entity.hasComponent<pod::PhysicsBody>(); withGraphic += entity.hasComponent<pod::Drawable>() && entity.getComponent<pod::Drawable>().id; withLights += graph->nodes[node].name.rfind( "light", 0 ) == 0;
				++namesBy[graph->nodes[node].name.substr( 0, graph->nodes[node].name.find( '_' ) )];
			}
			out << "entities=" << entities << " with_body=" << withBody << " with_graphic=" << withGraphic << " light_nodes=" << withLights << "\n";
			for ( auto& [set, count] : sets ) out << count << " x [ " << set << "]\n";
			size_t shown = 0;
			for ( auto& [name, count] : namesBy ) if ( shown++ < 14 ) out << "  " << name << " " << count << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "entities" ) {
			// `regions entities [on|off]`: what each entity is to a record (pristine, dirty, or why it can't be let go)
			// `regions entities ring <policy|same> [load] [keep] [budget] [nodes] [ms]`
			if ( arguments.size() > 1 && ( arguments[1] == "on" || arguments[1] == "off" ) ) {
				metadata.settings.despawn = arguments[1] == "on";
				metadata.checkTime = 0.0;
				return std::string( "despawn=" ) + ( metadata.settings.despawn ? "on" : "off" );
			}
			if ( arguments.size() > 1 && arguments[1] == "ring" ) {
				metadata.settings.entities.policy = arguments.size() > 2 && arguments[2] != "same" ? arguments[2] : "";
				metadata.settings.entities.load = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
				metadata.settings.entities.keep = arguments.size() > 4 ? number( arguments[4] ) : -1.0f;
				metadata.settings.entities.budget = arguments.size() > 5 ? (uint32_t) number( arguments[5] ) : 1;
				if ( arguments.size() > 6 ) metadata.settings.entities.nodes = (uint32_t) number( arguments[6] );
				if ( arguments.size() > 7 ) metadata.settings.entities.ms = number( arguments[7] );
				metadata.checkTime = 0.0;
				return "entities ring=" + ( metadata.settings.entities.policy.empty() ? uf::stl::string( "same" ) : metadata.settings.entities.policy );
			}
			auto* graph = graphOf( metadata );
			if ( !graph ) return "no graph";
			size_t counts[3] = {}, bytes = 0, regionsClean = 0;
			uf::stl::map<uf::stl::string, size_t> reasons;
			for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				bool clean = true;
				for ( int32_t node : metadata.regions.members[id] ) {
					if ( node >= (int32_t) graph->nodes.size() || !graph->nodes[node].entity ) continue;
					auto& entity = graph->nodes[node].entity->as<uf::Object>();
					auto found = metadata.baselines.find( node );
					auto capture = uf::record::capture( entity, found != metadata.baselines.end() ? found->second : graph->nodes[node].transform );
					if ( uf::object::persists( entity ) ) capture.kind = uf::record::Kind::COMPLEX, capture.why = "persists";
					++counts[(int) capture.kind]; bytes += capture.bytes.size();
					if ( capture.kind == uf::record::Kind::COMPLEX ) { clean = false; ++reasons[capture.why]; }
				}
				regionsClean += clean;
			}
			out << "entities: pristine=" << counts[0] << " dirty=" << counts[1] << " complex=" << counts[2] << " | record bytes=" << bytes << " | regions with none that cannot be let go of: " << regionsClean << " of " << metadata.regions.map.size() << "\n";
			for ( auto& [why, count] : reasons ) out << "  " << count << " x " << why << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "arrival" ) {
			// `regions arrival <metres>`: hold the viewer while a wanted draw within that isn't here, 0 off
			if ( arguments.size() > 1 ) metadata.settings.world.arrival = number( arguments[1] );
			size_t wanted = 0, missing = 0;
			if ( auto* graph = graphOf( metadata ) ) missing = missingNear( metadata, *graph, at, metadata.settings.world.arrival, &wanted );
			auto& scene = uf::scene::getCurrentScene();
			return "arrival=" + std::to_string( metadata.settings.world.arrival ) + " wanted_near=" + std::to_string( wanted ) + " missing=" + std::to_string( missing ) + " body=" + ( scene.getController().getUid() != scene.getUid() && scene.getController().hasComponent<pod::PhysicsBody>() ? "yes" : "no" ) + " held=" + ( metadata.holdUid != 0 ? "yes" : "no" );
		}
		if ( !arguments.empty() && arguments[0] == "draws" ) {
			// `regions draws [metres]`: world mesh draws near the viewer, in memory or not
			const float metres = arguments.size() > 1 ? number( arguments[1] ) : 10.0f;
			for ( uf::region::Id id = 0; id < metadata.drawMap.size(); ++id ) {
				const auto& bounds = metadata.drawMap.at( id ).bounds;
				const float away = bounds.distance( at );
				if ( away > metres ) continue;
				const auto state = metadata.worldStreamer.state( id );
				out << ( state == uf::region::Streamer::RESIDENT ? "in " : "OUT" ) << " draw " << id << " " << away << "m box " << bounds.lo.x << "," << bounds.lo.y << "," << bounds.lo.z << " " << bounds.hi.x << "," << bounds.hi.y << "," << bounds.hi.z << " rooms:";
				for ( auto room : metadata.drawRooms[id] ) out << " " << metadata.regions.map.at( room ).key;
				out << "\n";
			}
			out << "viewer room " << ( viewer == uf::region::NONE ? -1 : (long long) metadata.regions.map.at( viewer ).key ) << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "world" ) {
			metadata.settings.world.policy = arguments.size() > 1 && arguments[1] != "same" ? arguments[1] : "";
			metadata.settings.world.load = arguments.size() > 2 ? number( arguments[2] ) : -1.0f;
			metadata.settings.world.keep = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
			metadata.settings.world.lod = arguments.size() > 4 && arguments[4] == "lod";
			metadata.checkTime = 0.0;
			return "world=" + ( metadata.settings.world.policy.empty() ? uf::stl::string( "same" ) : metadata.settings.world.policy ) + ( metadata.settings.world.lod ? " lod" : "" );
		}
		if ( !arguments.empty() && arguments[0] == "hide" ) {
			// `regions hide on|off`: the draws of what is not resident are hidden (on), or all are shown (off)
			metadata.settings.hide = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.hide;
			size_t changed = 0;
			if ( !metadata.settings.hide ) for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) changed += showMembers( metadata, id, true );
			metadata.checkTime = 0.0;
			return std::string( "hide=" ) + ( metadata.settings.hide ? "on" : "off" ) + " shown=" + std::to_string( changed );
		}
		if ( !arguments.empty() && arguments[0] == "policy" ) {
			if ( arguments.size() > 1 ) metadata.settings.policy = arguments[1];
			metadata.settings.load = arguments.size() > 2 ? number( arguments[2] ) : -1.0f;
			metadata.settings.keep = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
			metadata.checkTime = 0.0;
			metadata.stats = {};
			return "policy=" + metadata.settings.policy;
		}
		if ( !arguments.empty() && arguments[0] == "list" ) {
			// every region: `key lo.xyz hi.xyz members : neighbour@x,y,z ...`
			for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				const auto& region = metadata.regions.map.at( id );
				out << region.key << " " << region.bounds.lo.x << " " << region.bounds.lo.y << " " << region.bounds.lo.z << " " << region.bounds.hi.x << " " << region.bounds.hi.y << " " << region.bounds.hi.z << " " << metadata.regions.members[id].size() << " :";
				const auto& next = metadata.regions.map.neighbours( id ); const auto& at = metadata.regions.map.portals( id );
				for ( size_t i = 0; i < next.size(); ++i ) out << " " << metadata.regions.map.at( next[i] ).key << "@" << at[i].x << "," << at[i].y << "," << at[i].z;
				out << "\n";
			}
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "check" ) {
			auto* host = uf::Entity::find( metadata.host );
			size_t members = 0, inside = 0, outside = 0, loose = 0, regionsOutside = 0;
			float farthest = 0.0f; size_t over1m = 0;
			if ( host && host->hasComponent<pod::Graph>() ) {
				auto& graph = host->getComponent<pod::Graph>();
				for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
					size_t before = outside;
					for ( int32_t node : metadata.regions.members[id] ) {
						++members;
						const auto& entity = graph.nodes[node].entity;
						const pod::Vector3f where = entity && entity->hasComponent<pod::Transform<>>() ? uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position : graph.nodes[node].transform.position;
						const float distance = metadata.regions.map.at( id ).bounds.distance( where );
						( distance <= 0.05f ? inside : outside )++;
						farthest = std::max( farthest, distance ); over1m += distance > 1.0f;
					}
					regionsOutside += outside != before;
				}
				for ( size_t node = 0; node < graph.nodes.size(); ++node ) loose += metadata.regions.regionOf[node] == uf::region::NONE;
			}
			size_t sized = 0, ends = 0; float widest = 0.0f, total = 0.0f;
			for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) for ( float radius : metadata.regions.map.radii( id ) ) { ++ends; if ( radius > 0.0f ) { ++sized; total += radius; widest = std::max( widest, radius ); } }
			out << "portal_ends=" << ends << " with_radius=" << sized << " mean_radius=" << ( sized ? total / sized : 0.0f ) << " widest=" << widest << " ";
			out << "regions=" << metadata.regions.map.size() << " members=" << members << " inside=" << inside << " outside=" << outside << " in_regions=" << regionsOutside << " farthest=" << farthest << " over_1m=" << over1m << " nodes_in_no_region=" << loose << " unresolved=" << metadata.regions.unresolved << " one_sided=" << metadata.regions.oneSided << "\n";
			return out.str();
		}
		size_t portals = 0;
		for ( uf::region::Id id = 0; id < metadata.regions.map.size(); ++id ) portals += metadata.regions.map.neighbours( id ).size();
		out << "policy=" << metadata.settings.policy << " load=" << metadata.streamer.settings.load << " keep=" << metadata.streamer.settings.keep << " regions=" << metadata.regions.map.size() << " portals=" << portals / 2 << " unresolved=" << metadata.regions.unresolved
			<< " resident=" << metadata.streamer.count( uf::region::Streamer::RESIDENT ) << " viewer=" << ( viewer == uf::region::NONE ? -1 : (long long) metadata.regions.map.at( viewer ).key ) << " loads=" << metadata.stats.loads << " unloads=" << metadata.stats.unloads << " evict=" << ( metadata.settings.evict ? "on" : "off" ) << " evicted=" << ( [&]{ auto* graph = graphOf( metadata ); return graph ? uf::graph::evictedMeshes( uf::graph::getStorage( *graph ) ) : (size_t) 0; }() ) << " loading=" << ( [&]{ auto* graph = graphOf( metadata ); return graph ? uf::graph::loadingMeshes( uf::graph::getStorage( *graph ) ) : (size_t) 0; }() ) << " evicted_kib=" << ( [&]{ auto* graph = graphOf( metadata ); return graph ? uf::graph::evictedBytes( *graph ) / 1024 : (size_t) 0; }() ) << " freeze=" << ( metadata.settings.freeze ? "on" : "off" ) << " frozen=" << ( [&]{ auto* host = uf::Entity::find( metadata.host ); size_t n = 0; if ( host && host->hasComponent<pod::Graph>() ) { auto& graph = host->getComponent<pod::Graph>(); for ( auto& list : metadata.regions.members ) for ( int32_t node : list ) n += node < (int32_t) graph.nodes.size() && graph.nodes[node].entity && graph.nodes[node].entity->frozen(); } return n; }() ) << " despawn=" << ( metadata.settings.despawn ? "on" : "off" ) << " taken=" << metadata.entityStats.taken << "/" << metadata.entityStats.refused << " brought=" << metadata.entityStats.brought << " bringing=" << metadata.bringing.size() << " made=" << metadata.entityStats.made << " bring_ms=" << metadata.entityStats.worst << "/" << metadata.entityStats.total << " node_ms=" << metadata.entityStats.worstNode << " node=" << metadata.entityStats.worstName << " records=" << metadata.records.size() << " waiting=" << metadata.waiting.size() << " stream=" << ( metadata.settings.stream ? "on" : "off" ) << " draws=" << ( [&]{ auto* graph = graphOf( metadata ); return graph ? uf::graph::worldDrawsResident( *graph ) : (size_t) 0; }() ) << "/" << metadata.drawCount << " orphans=" << metadata.orphans << " hide=" << ( metadata.settings.hide ? "on" : "off" ) << " hidden=" << ( [&]{ auto* host = uf::Entity::find( metadata.host ); return host && host->hasComponent<pod::Graph>() ? uf::graph::hiddenCount( uf::graph::getStorage( host->getComponent<pod::Graph>() ) ) : (size_t) 0; }() ) << "\n";
		uf::stl::vector<uf::region::Score> resident;
		for ( auto id : metadata.streamer.active() ) resident.push_back( { id, 0.0f } );
		out << "resident:"; keys( resident ); out << "\n";
		return out.str();
	}
}

void ext::WorldRegionBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::WorldRegionBehavior::Metadata>();

	uf::description::load( self, metadata );

	metadata.loaded();

	// behaviors of a map's entity that hold nothing the map doesn't remake: what it plays starts again, what it lights is lit again
	uf::record::allow( TYPE_HASH( ext::AudioEmitterBehavior::Metadata ) );
	uf::record::allow( TYPE_HASH( ext::LightBehavior::Metadata ) );
	uf::record::allow( TYPE_HASH( uf::GraphBehavior::Metadata ) );
	instances().push_back( &self );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		uf::console::registerCommand( "regions", "The world regions kept resident: `regions` (what is resident), `regions compare [metres] [portals] [view] [walked]` (the policies, at where the viewer is), `regions list`, `regions check`, `regions truth [rays] [range]` (what rays see), `regions policy <distance|hops|path|view|pvs|path+view> [load] [keep]`, `regions hide [on|off]`, `regions evict [on|off]`, `regions geometry <policy|same> [load] [keep]`, `regions stream [on|off]`, `regions world <policy|same> [load] [keep] [lod]`, `regions draws [metres]`, `regions arrival [metres]`, `regions members`, `regions kept` (what records of the scene's entities would keep of their properties), `regions despawn|spawn <region key|all>`, `regions entities [on|off|ring ...]`, `regions freeze [on|off]`, `regions activity <policy|same> [load] [keep]`", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
			if ( instances().empty() ) return "no world region behavior in the scene";
			auto& metadata = instances().front()->getComponent<ext::WorldRegionBehavior::Metadata>();
			return describe( metadata, arguments );
		});
	}
	this->addHook( "region:Look.%UID%", [&](){ if ( findRegions( self ) || metadata.built ) look( self ); });
}
void ext::WorldRegionBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::WorldRegionBehavior::Metadata>();
	auto& scene = uf::scene::getCurrentScene();
	if ( scene.getController().getUid() == scene.getUid() ) return; // nobody to look from yet

	const double now = uf::time::current;
	if ( metadata.built && ( metadata.settings.stream || metadata.settings.despawn ) && metadata.settings.world.arrival > 0.0f && uf::vector::norm( viewerOf( metadata ) - metadata.lastAt ) > metadata.settings.world.arrival ) metadata.checkTime = 0.0;
	if ( metadata.checkTime > now ) {
		if ( metadata.built && metadata.settings.debug.draw ) drawRegions( metadata );
		return;
	}
	metadata.checkTime = now + ( metadata.pending ? 0.0 : metadata.settings.cooldown );
	// records given to what is here (a save loaded), whatever it keeps
	if ( !metadata.waiting.empty() ) if ( auto* graph = graphOf( metadata ) ) { giveRecords( metadata, *graph ); if ( !metadata.waiting.empty() ) metadata.checkTime = now; }
	// (nothing it keeps: every scene has it, this renderer streams nothing unless told)
	const auto& on = metadata.settings;
	if ( !( on.stream || on.hide || on.evict || on.freeze || on.despawn ) && !on.debug.draw ) return;
	findRegions( self );
	if ( !metadata.built ) { metadata.checkTime = now + std::max( metadata.settings.cooldown, 2.0f ); return; } // (a world with none, or none yet: looked for again now and then)
	look( self );
	if ( metadata.settings.debug.draw ) drawRegions( metadata );
}
void ext::WorldRegionBehavior::render( uf::Object& self ){}
void ext::WorldRegionBehavior::destroy( uf::Object& self ){
	holdViewer( this->getComponent<ext::WorldRegionBehavior::Metadata>(), false ); // nobody is left to let it go
	auto& list = instances();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
const uf::property::Table& ext::WorldRegionBehavior::Metadata::properties() {
	using Self = ext::WorldRegionBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "regions", {
		UF_PROPERTY( settings.policy, "regions.policy", "distance, hops, path, view, pvs, joined by +; auto = world's" ),
		UF_PROPERTY( settings.load, "regions.load", "load range, metres or portals; -1 = policy's" ),
		UF_PROPERTY( settings.keep, "regions.keep", "keep range; -1 = policy's" ),
		UF_PROPERTY( settings.slack, "regions.slack", "region boundary slack, metres" ).min( 0 ),
		UF_PROPERTY( settings.view, "regions.view", "seen regions count as this far, metres" ).min( 0 ),
		UF_PROPERTY( settings.cooldown, "regions.cooldown", "seconds between checks" ).min( 0 ),
		UF_PROPERTY( settings.budget, "regions.budget", "regions loaded per check; 0 = all" ),
		UF_PROPERTY( settings.hide, "regions.hide", "hide unkept regions" ),
		UF_PROPERTY( settings.freeze, "regions.freeze", "freeze inactive regions" ),
		UF_PROPERTY( settings.evict, "regions.evict", "evict far regions' meshes" ),
		UF_PROPERTY( settings.despawn, "regions.despawn", "despawn far entities, restore later" ),
		UF_PROPERTY( settings.streaming, "regions.stream", "stream world draws; auto = renderer's" ).effects( STREAM ),
		UF_PROPERTY( settings.entities.policy, "regions.entities.policy", "entity ring; none = regions.policy" ),
		UF_PROPERTY( settings.entities.load, "regions.entities.load", "entity load range; -1 = ring's" ),
		UF_PROPERTY( settings.entities.keep, "regions.entities.keep", "entity keep range; -1 = ring's" ),
		UF_PROPERTY( settings.entities.budget, "regions.entities.budget", "regions with entities loaded per check" ),
		UF_PROPERTY( settings.entities.nodes, "regions.entities.nodes", "entities respawned per check (min 1)" ),
		UF_PROPERTY( settings.entities.ms, "regions.entities.ms", "ms per check; 0 = unlimited" ).min( 0 ),
		UF_PROPERTY( settings.world.policy, "regions.world.policy", "world draw ring; none = regions.policy" ),
		UF_PROPERTY( settings.world.load, "regions.world.load", "world draw load range; -1 = ring's" ),
		UF_PROPERTY( settings.world.keep, "regions.world.keep", "world draw keep range; -1 = ring's" ),
		UF_PROPERTY( settings.world.lod, "regions.world.lod", "coarser LOD for far draws" ),
		UF_PROPERTY( settings.world.arrival, "regions.world.arrival", "wait for draws within this, metres; 0 = off" ).min( 0 ),
		UF_PROPERTY( settings.geometry.policy, "regions.geometry.policy", "mesh ring; none = regions.policy" ),
		UF_PROPERTY( settings.geometry.load, "regions.geometry.load", "mesh load range; -1 = ring's" ),
		UF_PROPERTY( settings.geometry.keep, "regions.geometry.keep", "mesh keep range; -1 = ring's" ),
		UF_PROPERTY( settings.activity.policy, "regions.activity.policy", "activity ring; none = regions.policy" ),
		UF_PROPERTY( settings.activity.load, "regions.activity.load", "active range; -1 = ring's" ),
		UF_PROPERTY( settings.activity.keep, "regions.activity.keep", "kept-active range; -1 = ring's" ),
		UF_PROPERTY( settings.debug.draw, "regions.debug.draw", "draw regions" ),
		UF_PROPERTY( settings.debug.log, "regions.debug.log", "log activity" ),
	} );
	return table;
}
namespace {
	// whether its world's draws are streamed, of this renderer
	void streamed( ext::WorldRegionBehavior::Metadata& metadata ) {
		using Streaming = ext::WorldRegionBehavior::Streaming;
		metadata.settings.stream = metadata.settings.streaming == Streaming::AUTO ? uf::renderer::caps().streams : metadata.settings.streaming == Streaming::ON;
	}
	// what a change of one of its properties makes again: whether it streams, and a look
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::WorldRegionBehavior::Metadata>();
		if ( property.changes & ext::WorldRegionBehavior::STREAM ) ::streamed( metadata );
		metadata.checkTime = 0.0;
	}
	static uf::StaticInitialization worldRegionProperties( []{ uf::property::bind<ext::WorldRegionBehavior::Metadata>( ::changed ); } );
}
#undef this

void ext::WorldRegionBehavior::Metadata::loaded() {
	::streamed( *this );
}
