#include "behavior.h"
#include <limen/engine/description/description.h>

#include <limen/engine/graph/graph.h>
#include <limen/engine/graph/visibility.h>
#include <limen/engine/object/freeze.h>
#include <limen/engine/object/behavior.h>
#include <limen/engine/object/behaviors/graph.h>
#include <limen/engine/object/behaviors/lua.h>
#include <limen/engine/graph/residency.h>
#if !LIMEN_ENV_DREAMCAST
#include <limen/engine/gi/static.h>
#endif
#include <limen/engine/graph/spawn.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/memory/map.h>
#include <limen/engine/io/io.h>
#include <limen/utils/io/file.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/debug/draw.h>
#include <limen/utils/renderer/scene.h>
#include <limen/utils/io/console.h>
#include <limen/utils/math/physics/narrowphase/ray.h>
#include <limen/ext/json/json.h>
#include <limen/utils/time/time.h>
#include <limen/utils/init/init.h>
#include <limen/engine/property/entity.h>

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <limits>
#include <sstream>

namespace {
	void streamed( limen::WorldRegionBehavior::State& );
}

LIMEN_BEHAVIOR_REGISTER_CPP(limen::WorldRegionBehavior)
LIMEN_BEHAVIOR_TRAITS_CPP(limen::WorldRegionBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

namespace {
	// a policy name: measures joined by +, e.g. `path+view`
	struct Policy {
		bool distance = false, hops = false, path = false, view = false, pvs = false;
		bool alone() const { return int( distance ) + int( hops ) + int( path ) + int( view ) + int( pvs ) <= 1; }
	};
	Policy policyOf( const limen::stl::string& name ) {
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
	// "auto" picks by the world's data: a BSP's PVS, else portals to walk as Dark's rooms, else distance
	Policy policyFor( const limen::WorldRegionBehavior::State& metadata, const limen::stl::string& name ) {
		if ( name != "auto" ) return ::policyOf( name );
		const auto& map = metadata.regions.map;
		bool sees = false, links = false;
		for ( limen::region::Id id = 0; id < map.size() && !sees; ++id ) { sees = !map.visible( id ).empty(); links = links || !map.neighbours( id ).empty(); }
		return ::policyOf( sees ? "pvs" : links ? "path" : "distance" );
	}
	float defaultLoad( const Policy& policy ) { return policy.hops ? 2.0f : ( policy.pvs ? 60.0f : 40.0f ); }
	float defaultKeep( const Policy& policy ) { return policy.hops ? 3.0f : ( policy.pvs ? 75.0f : 50.0f ); }
	// keep range when only load is set: one portal more, or a quarter farther
	float keepFor( const Policy& policy, float load ) { return policy.hops ? load + 1.0f : load * 1.25f; }

	limen::stl::vector<limen::Object*>& instances() {
		static auto* list = new limen::stl::vector<limen::Object*>;
		return *list;
	}

	// null when gone or not entered
	limen::Object* rootOf( const limen::WorldRegionBehavior::State& metadata ) {
		auto* root = limen::Entity::find( metadata.root );
		return root && limen::graph::instanceOf( std::as_const( *root ) ) ? root : NULL;
	}

	// the controller relative to the root's entity, by translation only
	pod::Vector3f viewerOf( const limen::WorldRegionBehavior::State& metadata ) {
		auto& controller = limen::scene::current().getController();
		pod::Vector3f position = limen::transform::flatten( controller.getComponent<pod::Transform<>>() ).position;
		if ( auto* root = ::rootOf( metadata ); root && root->hasComponent<pod::Transform<>>() ) position = position - limen::transform::flatten( root->getComponent<pod::Transform<>>() ).position;
		return position;
	}

	void letGo( limen::WorldRegionBehavior::State& metadata );
	// the regions of the nearest root at or above it, read once per instance and model
	bool findRegions( limen::Object& self ) {
		auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
		if ( auto* root = metadata.built ? ::rootOf( metadata ) : NULL ) {
			const auto& instance = *limen::graph::instanceOf( std::as_const( *root ) );
			if ( metadata.instance.lock() == instance.lifetime && metadata.nodes == instance.model->nodes.size() ) return false;
		}
		for ( limen::Entity* entity = &self; entity; entity = entity->hasParent() ? &entity->getParent() : nullptr ) {
			auto& root = entity->as<limen::Object>();
			const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
			if ( !instance || instance->model->nodes.empty() ) continue;
			limen::region::RootRegions regions;
			if ( limen::region::fromRoot( root, regions ) == 0 && limen::graph::worldDrawCount( root ) == 0 ) continue;
			const auto& nodes = instance->model->nodes;
			// another instance (a reload's) made every entity anew: what is away is taken again, an away one's record goes to the entity made for it
			if ( metadata.root != root.uid() || metadata.instance.lock() != instance->lifetime ) {
				metadata.entityStreamer = limen::region::Streamer();
				metadata.removed.clear();
				metadata.bringing.clear();
				::letGo( metadata );
				for ( auto& [ key, bytes ] : metadata.records ) { auto& waiting = metadata.waiting[key]; waiting.bytes = std::move( bytes ); waiting.since = limen::time::current; }
				metadata.records.clear();
			}
			metadata.regions = std::move( regions );
			metadata.root = root.uid();
			metadata.instance = instance->lifetime;
			metadata.nodes = nodes.size();
			metadata.built = true;
			{
				static uint64_t made = 0;
				auto& boxes = metadata.boxes;
				const auto& map = metadata.regions.map;
				boxes.lo.clear(); boxes.hi.clear(); boxes.region.clear();
				// (none where no region sees another: rooms without a PVS leave nothing out)
				bool sees = false;
				for ( limen::region::Id id = 0; id < map.size() && !sees; ++id ) sees = !map.visible( id ).empty();
				boxes.version = sees ? ++made : 0;
				const auto box = [&]( const limen::region::Bounds& b, limen::region::Id id ) { boxes.lo.push_back( b.lo ); boxes.hi.push_back( b.hi ); boxes.region.push_back( id ); };
				for ( limen::region::Id id = 0; id < map.size() && sees; ++id ) {
					const auto& region = map.at( id );
					if ( !region.bounds.valid ) continue; // (an anchor's: no box to meet)
					if ( region.parts.empty() ) box( region.bounds, id );
					else for ( const auto& part : region.parts ) box( part, id );
				}
			}
			metadata.streamer = limen::region::Streamer();
			metadata.activity = limen::region::Streamer();
			metadata.geometry = limen::region::Streamer();
			metadata.worldStreamer = limen::region::Streamer();
			metadata.drawCount = 0;
			metadata.evictRetry.clear();
			for ( auto& members : metadata.regions.members ) for ( int32_t node : members ) if ( node < (int32_t) nodes.size() && nodes[node].mesh >= 0 ) metadata.evictRetry.insert( nodes[node].mesh );
			LIMEN_MSG_DEBUG_IN( Scene, "Regions: {} of {} ({} nodes, {} portals that name nothing)", metadata.regions.map.size(), instance->model->uri, nodes.size(), metadata.regions.unresolved );
			return true;
		}
		return false;
	}

	size_t showMembers( limen::WorldRegionBehavior::State& metadata, limen::region::Id id, bool shown ) {
		auto* root = ::rootOf( metadata );
		if ( !root ) return 0;
		size_t changed = 0;
		const auto& nodes = limen::graph::modelOf( *root ).nodes;
		for ( int32_t node : metadata.regions.members[id] ) if ( node < (int32_t) nodes.size() ) changed += limen::graph::setHidden( *root, nodes[node], !shown );
		return changed;
	}

	// freeze or thaw entities of a region, returns how many changed
	size_t freezeMembers( limen::WorldRegionBehavior::State& metadata, limen::region::Id id, bool frozen ) {
		auto* found = ::rootOf( metadata );
		if ( !found ) return 0;
		auto& root = *found;
		size_t changed = 0;
		const size_t count = limen::graph::modelOf( root ).nodes.size();
		for ( int32_t node : metadata.regions.members[id] ) {
			auto* spawned = node < (int32_t) count ? limen::graph::entityOf( root, node ) : NULL;
			if ( !spawned || limen::graph::despawned( root, node ) ) continue; // detached: frozen as it left
			auto& entity = *spawned;
			if ( frozen && limen::object::persists( entity ) ) continue;
			if ( !frozen && metadata.grounding.count( entity.uid() ) ) continue; // its ground is not in: thawed when it is
			if ( entity.frozen() == frozen ) continue;
			limen::object::freeze( entity, frozen );
			++changed;
		}
		return changed;
	}

	// a region's nodes' meshes, unique, by index
	limen::stl::vector<int32_t> meshesOf( limen::WorldRegionBehavior::State& metadata, limen::Object& root, limen::region::Id id ) {
		limen::stl::vector<int32_t> meshes;
		const auto& nodes = limen::graph::modelOf( root ).nodes;
		for ( int32_t node : metadata.regions.members[id] ) {
			if ( node >= (int32_t) nodes.size() ) continue;
			const int32_t mesh = nodes[node].mesh;
			if ( mesh >= 0 && std::find( meshes.begin(), meshes.end(), mesh ) == meshes.end() ) meshes.push_back( mesh );
		}
		return meshes;
	}
	// 0 for text; std::stof would throw
	float number( const limen::stl::string& text ) {
		return std::strtof( text.c_str(), NULL );
	}

	void buildDraws( limen::WorldRegionBehavior::State& metadata, limen::Object& root ) {
		metadata.drawMap = limen::region::Map();
		metadata.drawRooms.clear();
		metadata.worldStreamer = limen::region::Streamer();
		metadata.orphans = 0;
		limen::stl::vector<pod::Vector3f> lo, hi;
		limen::stl::vector<uint32_t> chunkOf;
		if ( !limen::graph::worldDrawBoxes( root, lo, hi, &chunkOf ) ) { metadata.drawCount = 0; return; }
		for ( size_t draw = 0; draw < lo.size(); ++draw ) {
			limen::region::Region region;
			region.bounds.lo = lo[draw]; region.bounds.hi = hi[draw]; region.bounds.valid = true;
			region.key = draw;
			metadata.drawMap.add( region );
		}
		metadata.drawRooms.resize( lo.size() );
		// a world chunked into regions by its importer, Source's clusters, maps each draw to them; else by box overlap
		const auto& chunks = metadata.regions.chunks;
		for ( size_t draw = 0; draw < lo.size(); ++draw ) {
			if ( draw < chunkOf.size() && chunkOf[draw] < chunks.size() ) {
				for ( const auto cluster : chunks[chunkOf[draw]] ) {
					const auto id = metadata.regions.map.find( (uint64_t) cluster );
					if ( id != limen::region::NONE ) metadata.drawRooms[draw].push_back( id );
				}
			}
			if ( metadata.drawRooms[draw].empty() ) metadata.regions.map.overlapping( metadata.drawMap.at( (limen::region::Id) draw ).bounds, metadata.drawRooms[draw] );
			metadata.orphans += metadata.drawRooms[draw].empty();
		}
		metadata.roomDraws.assign( metadata.regions.map.size(), {} );
		for ( size_t draw = 0; draw < lo.size(); ++draw ) for ( const auto room : metadata.drawRooms[draw] ) metadata.roomDraws[room].push_back( (uint32_t) draw );
		metadata.drawCount = lo.size();
	}

	bool drawInMemory( limen::Object& root, size_t draw ) {
		const auto& model = limen::graph::modelOf( root );
		const int32_t index = model.world;
		if ( index < 0 || index >= (int32_t) model.nodes.size() ) return true;
		const int32_t mesh = model.nodes[index].mesh;
		if ( mesh < 0 || mesh >= (int32_t) model.meshes.size() ) return true;
		auto& primitives = limen::graph::ofHolder<limen::graph::Resources>( root ).primitives.map[model.meshes[mesh]];
		return draw >= primitives.size() || primitives[draw].drawCommand.indices > 0 || primitives[draw].lod.levels[0].indices == 0;
	}

	size_t missingNear( limen::WorldRegionBehavior::State& metadata, limen::Object& root, const pod::Vector3f& at, float metres, size_t* wanted = NULL ) {
		size_t missing = 0, near = 0;
		for ( limen::region::Id id = 0; id < metadata.drawMap.size(); ++id ) {
			const auto state = metadata.worldStreamer.state( id );
			if ( state != limen::region::Streamer::RESIDENT && state != limen::region::Streamer::LOADING ) continue;
			if ( metadata.drawMap.at( id ).bounds.distance( at ) > metres ) continue;
			++near;
			missing += !drawInMemory( root, id );
		}
		if ( wanted ) *wanted = near;
		return missing;
	}

	// the viewer is held or let go, what is held belongs to one entity
	void holdViewer( limen::WorldRegionBehavior::State& metadata, bool held ) {
		if ( held ) {
			auto& scene = limen::scene::current();
			auto& controller = scene.getController();
			if ( metadata.holdUid != 0 || controller.uid() == scene.uid() ) return;
			// freeze the entity, not the body: the script sets velocity every tick
			limen::object::freeze( controller.as<limen::Object>(), true );
			metadata.holdUid = controller.uid();
			metadata.holdSince = limen::time::current;
		} else if ( metadata.holdUid != 0 ) {
			if ( auto* entity = limen::Entity::find( metadata.holdUid ) ) limen::object::freeze( entity->as<limen::Object>(), false );
			metadata.holdUid = 0;
		}
	}

	// a graph node's mesh body whose mesh is in, as its graph makes it (limen::graph::reload): until then it is ground, or a body, still to come
	bool bodyMade( limen::Object& entity ) {
		if ( !entity.hasComponent<pod::PhysicsBody>() ) return false;
		const auto& collider = entity.getComponent<pod::PhysicsBody>().collider;
		if ( collider.type != pod::ShapeType::MESH && collider.type != pod::ShapeType::CONVEX_HULL ) return false;
		return collider.mesh.mesh && collider.mesh.mesh->vertex.count > 0 && collider.mesh.bvh && !collider.mesh.bvh->indices.empty();
	}
	struct Box { pod::Vector3f lo, hi; };
	// the scene's graphs' static mesh bodies still to be made, by where their meshes will be; whether any mesh body is still to be made
	bool unmadeGround( limen::Object& scene, limen::stl::vector<Box>& out ) {
		bool any = false;
		scene.process( [&]( limen::Entity* e ) {
			auto& root = e->as<limen::Object>();
			const auto* instance = limen::graph::instanceOf( std::as_const( root ) );
			if ( !instance ) return;
			const auto& model = *instance->model;
			auto& primitives = limen::graph::ofHolder<limen::graph::Resources>( root ).primitives.map;
			for ( int32_t node = 0; node < (int32_t) model.nodes.size(); ++node ) {
				auto* entity = instance->entityOf( node );
				const int32_t mesh = model.nodes[node].mesh;
				if ( !entity || mesh < 0 || mesh >= (int32_t) model.meshes.size() || limen::graph::despawned( root, node ) ) continue;
				const auto& physics = limen::ObjectBehavior::physicsOf( *entity );
				if ( !limen::ObjectBehavior::ofItsMesh( physics ) || ::bodyMade( *entity ) ) continue;
				any = true;
				if ( physics.mass != 0.0f ) continue; // what moves is looked at itself
				const auto found = primitives.find( model.meshes[mesh] );
				if ( found == primitives.end() ) continue;
				const auto matrix = limen::transform::model( entity->getComponent<pod::Transform<>>(), true );
				const float far = std::numeric_limits<float>::max();
				Box box = { { far, far, far }, { -far, -far, -far } };
				for ( const auto& primitive : found->second ) {
					const auto& bounds = primitive.instance.bounds;
					if ( !( bounds.min.x <= bounds.max.x && bounds.min.y <= bounds.max.y && bounds.min.z <= bounds.max.z ) ) continue;
					for ( int corner = 0; corner < 8; ++corner ) {
						const pod::Vector3f point = { corner & 1 ? bounds.max.x : bounds.min.x, corner & 2 ? bounds.max.y : bounds.min.y, corner & 4 ? bounds.max.z : bounds.min.z };
						const auto at = limen::matrix::multiply( matrix, point, 1.0f );
						box.lo = limen::vector::min( box.lo, at ); box.hi = limen::vector::max( box.hi, at );
					}
				}
				if ( box.lo.x <= box.hi.x ) out.push_back( box );
			}
		});
		return any;
	}
	// a member's region's activity keeps it frozen (`regions.freeze`)
	bool activityHolds( limen::WorldRegionBehavior::State& metadata, limen::Object& entity ) {
		if ( !metadata.settings.freeze ) return false;
		limen::Object* root = NULL;
		const auto* node = limen::graph::nodeOf( entity, &root );
		if ( !node || !root || root != ::rootOf( metadata ) ) return false;
		const auto index = node - limen::graph::modelOf( *root ).nodes.data();
		if ( index < 0 || index >= (ptrdiff_t) metadata.regions.regionOf.size() || metadata.regions.regionOf[index] == limen::region::NONE ) return false;
		const auto state = metadata.activity.state( metadata.regions.regionOf[index] );
		return state == limen::region::Streamer::UNLOADED || state == limen::region::Streamer::UNLOADING;
	}
	// thaws what was frozen for its ground, all of it (streaming off)
	void ungrounded( limen::WorldRegionBehavior::State& metadata ) {
		for ( const auto uid : metadata.grounding ) if ( auto* entity = limen::Entity::find( uid ) ) if ( !::activityHolds( metadata, entity->as<limen::Object>() ) ) limen::object::freeze( entity->as<limen::Object>(), false );
		metadata.grounding.clear();
	}
}
// rings nest, at load too, before the first step of what is made where the world has not come yet. Its ground: the world draws of its region (its room
// or cluster; else the draws about where it is), wanted and in memory, and any graph's static mesh body still to be made under it; a mesh body of its
// own is in too. Looked at every tick while a graph is read, a draw came or went, or a mesh body is still to come, else every `cooldown` for what moved
void limen::WorldRegionBehavior::settle( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	auto& scene = limen::scene::current();
	const double now = limen::time::current;
	if ( metadata.built || now >= metadata.ground.retry ) {
		::findRegions( self );
		if ( !metadata.built ) metadata.ground.retry = now + std::max( metadata.settings.cooldown, 2.0f );
	}
	auto* root = metadata.built ? ::rootOf( metadata ) : NULL;
	if ( root && limen::graph::worldDrawCount( *root ) != metadata.drawCount ) ::buildDraws( metadata, *root );
	const bool draws = root && metadata.drawCount > 0;
	limen::stl::vector<uint8_t> in( draws ? metadata.drawCount : 0, 0 );
	size_t resident = 0;
	for ( size_t draw = 0; draw < in.size(); ++draw ) {
		in[draw] = ( !metadata.settings.stream || draw >= metadata.drawLevels.size() || metadata.drawLevels[draw] >= 0 ) && ::drawInMemory( *root, draw );
		resident += in[draw];
	}
	if ( !limen::graph::reading() && resident == metadata.ground.resident && !metadata.ground.pending && now < metadata.ground.next ) return;
	metadata.ground.resident = resident;
	metadata.ground.next = now + metadata.settings.cooldown;
	limen::stl::vector<::Box> unmade;
	metadata.ground.pending = ::unmadeGround( scene, unmade );
	std::erase_if( metadata.grounding, []( size_t uid ) { return !limen::Entity::find( uid ); } );

	const pod::Vector3f offset = root && root->hasComponent<pod::Transform<>>() ? limen::transform::flatten( root->getComponent<pod::Transform<>>() ).position : pod::Vector3f{};
	const float slack = metadata.settings.slack;
	// under a box: inside it across, and not all of it above
	const auto under = [&]( const pod::Vector3f& lo, const pod::Vector3f& hi, const pod::Vector3f& at, float top ) {
		return at.x >= lo.x - slack && at.x <= hi.x + slack && at.z >= lo.z - slack && at.z <= hi.z + slack && lo.y <= top;
	};
	auto& controller = scene.getController();
	size_t froze = 0, thawed = 0;
	scene.process( [&]( limen::Entity* e ) {
		auto& entity = e->as<limen::Object>();
		if ( &entity == &controller || !entity.hasComponent<pod::PhysicsBody>() ) return; // (the viewer is held, see holdViewer)
		const auto& body = entity.getComponent<pod::PhysicsBody>();
		if ( !body.world || ( body.inverseMass == 0.0f && !( body.activity.frozen && body.activity.frozenInverseMass > 0.0f ) ) ) return; // what never moves
		const auto at = limen::transform::flatten( entity.getComponent<pod::Transform<>>() ).position;
		const bool bounded = body.bounds.min.x <= body.bounds.max.x && body.bounds.min.y <= body.bounds.max.y;
		const float top = bounded ? body.bounds.max.y : at.y;
		bool settled = !limen::ObjectBehavior::ofItsMesh( limen::ObjectBehavior::physicsOf( entity ) ) || ::bodyMade( entity );
		if ( settled && draws ) {
			const auto local = at - offset;
			const auto region = metadata.regions.map.locate( local, slack );
			if ( region != limen::region::NONE && region < metadata.roomDraws.size() && !metadata.roomDraws[region].empty() ) {
				for ( const auto draw : metadata.roomDraws[region] ) if ( !in[draw] ) { settled = false; break; }
			} else for ( size_t draw = 0; draw < in.size() && settled; ++draw ) {
				const auto& bounds = metadata.drawMap.at( (limen::region::Id) draw ).bounds;
				if ( !in[draw] && under( bounds.lo, bounds.hi, local, top - offset.y ) ) settled = false;
			}
		}
		for ( size_t i = 0; i < unmade.size() && settled; ++i ) if ( under( unmade[i].lo, unmade[i].hi, at, top ) ) settled = false;
		const auto uid = entity.uid();
		if ( !settled ) {
			metadata.grounding.insert( uid );
			if ( !entity.frozen() ) { limen::object::freeze( entity, true ); ++froze; }
		} else if ( metadata.grounding.erase( uid ) && !::activityHolds( metadata, entity ) ) {
			limen::object::freeze( entity, false );
			++thawed;
		}
	});
	if ( metadata.settings.debug.log && ( froze || thawed ) ) LIMEN_MSG_DEBUG_IN( Scene, "Regions: {} frozen and {} thawed by the ground under them ({} held, {} draws of {} in, {} static bodies to come)", froze, thawed, metadata.grounding.size(), resident, metadata.drawCount, unmade.size() );
}
namespace {
	struct DrawProvider : limen::region::Provider {
		limen::WorldRegionBehavior::State& metadata;
		explicit DrawProvider( limen::WorldRegionBehavior::State& metadata ) : metadata( metadata ) {}
		void load( limen::region::Id id ) override { metadata.worldStreamer.loaded( id ); }
		void unload( limen::region::Id id ) override { metadata.worldStreamer.unloaded( id ); }
	};

	// the pose its description layers place it at, which records are taken against
	pod::Transform<> placedAt( limen::Object& entity ) {
		const auto* origin = limen::description::originOf( entity );
		return origin ? limen::description::placed( origin->layers() ) : pod::Transform<>{};
	}

	// despawns a region's entities per `regions.entities.away`: destroy records what differs from their description, keeping a record not given yet (to
	// one detached before the setting changed, or back too briefly for its scripts) as its own; detach keeps them alive and owned here
	// 2: one persists or cannot be recorded, so all stay for the `freeze` ring
	uint8_t takeMembers( limen::WorldRegionBehavior::State& metadata, limen::Object& root, limen::region::Id id ) {
		const bool keep = metadata.settings.entities.away == limen::WorldRegionBehavior::Away::DETACH;
		limen::stl::vector<std::pair<uint64_t, limen::stl::vector<uint8_t>>> captured;
		limen::stl::unordered_set<uint64_t> pending;
		const auto& model = limen::graph::modelOf( root );
		const size_t count = model.nodes.size();
		for ( int32_t node : metadata.regions.members[id] ) {
			auto* spawned = node < (int32_t) count ? limen::graph::entityOf( root, node ) : NULL;
			if ( !spawned ) continue;
			auto& entity = *spawned;
			if ( limen::object::persists( entity ) ) return 2;
			if ( keep ) continue; // detached whole: nothing recorded
			const auto key = limen::graph::keyOf( model, node );
			if ( metadata.waiting.count( key ) || ( limen::graph::despawned( root, node ) && metadata.records.count( key ) ) ) { pending.insert( key ); continue; }
			auto capture = limen::record::capture( entity, ::placedAt( entity ) );
			if ( capture.kind == limen::record::Kind::COMPLEX ) {
				if ( metadata.settings.debug.log ) LIMEN_MSG_DEBUG_IN( Scene, "Regions: {} of region {} is not let go of: {}", limen::graph::nameOf( model, node ), metadata.regions.map.at( id ).key, capture.why );
				return 2;
			}
			if ( capture.kind == limen::record::Kind::DIRTY ) captured.emplace_back( key, std::move( capture.bytes ) );
		}
		for ( int32_t node : metadata.regions.members[id] ) {
			const auto key = limen::graph::keyOf( model, node );
			// a record still waiting is applied on return
			if ( auto waited = metadata.waiting.find( key ); waited != metadata.waiting.end() ) {
				if ( keep || pending.count( key ) ) metadata.records[key] = std::move( waited->second.bytes );
				metadata.waiting.erase( waited );
			}
			if ( !keep && !pending.count( key ) ) metadata.records.erase( key );
		}
		for ( auto& [key, bytes] : captured ) metadata.records[key] = std::move( bytes );
		limen::stl::vector<limen::Object*> out;
		for ( int32_t node : metadata.regions.members[id] ) limen::graph::despawn( root, node, keep ? &out : NULL );
		for ( auto* entity : out ) metadata.detached.insert( entity->uid() );
		return 1;
	}
	// prunes detached entries put back or gone
	void stillOut( limen::WorldRegionBehavior::State& metadata ) {
		std::erase_if( metadata.detached, []( size_t uid ) { auto* entity = limen::Entity::find( uid ); return !entity || entity->hasParent(); } );
	}
	// detached entities with their descendants
	size_t detachedCount( limen::WorldRegionBehavior::State& metadata ) {
		::stillOut( metadata );
		size_t count = 0;
		for ( auto uid : metadata.detached ) limen::Entity::find( uid )->process( [&]( limen::Entity* ) { ++count; } );
		return count;
	}
	// on scene unload or removal; nothing else frees them
	void letGo( limen::WorldRegionBehavior::State& metadata ) {
		for ( auto uid : metadata.detached ) if ( auto* entity = limen::Entity::find( uid ); entity && !entity->hasParent() ) entity->queueDeletion();
		metadata.detached.clear();
	}

	// respawns a region's entities a few nodes per update; true when complete
	bool bringMembers( limen::WorldRegionBehavior::State& metadata, limen::Object& root, limen::region::Id id, size_t& cursor, size_t& budget, const std::chrono::steady_clock::time_point& deadline ) {
		const auto& model = limen::graph::modelOf( root );
		const auto& members = metadata.regions.members[id];
		while ( cursor < members.size() && budget > 0 ) {
			const auto began = std::chrono::steady_clock::now();
			const size_t respawned = limen::graph::spawn( root, members[cursor++] );
			const auto ended = std::chrono::steady_clock::now();
			if ( const double took = std::chrono::duration<double, std::milli>( ended - began ).count(); respawned > 0 && took > metadata.entityStats.worstNode ) { metadata.entityStats.worstNode = took; metadata.entityStats.worstName = limen::graph::nameOf( model, members[cursor - 1] ); }
			metadata.entityStats.respawned += respawned;
			budget = respawned >= budget || ended >= deadline ? 0 : budget - respawned;
		}
		if ( cursor < members.size() ) return false;
		for ( int32_t node : members ) {
			const auto key = limen::graph::keyOf( model, node );
			auto found = metadata.records.find( key );
			if ( found == metadata.records.end() ) continue;
			auto& waiting = metadata.waiting[key];
			waiting.bytes = std::move( found->second );
			waiting.since = limen::time::current;
			metadata.records.erase( found );
		}
		if ( !metadata.detached.empty() ) ::stillOut( metadata ); // those put back are no longer owned here
		return true;
	}

	// switching detach to destroy: away regions' detached entities are recorded and destroyed; a region with one that cannot be recorded is put back
	// and left in the scene, as destroy leaves it; one already returning returns
	void dropDetached( limen::WorldRegionBehavior::State& metadata ) {
		auto* root = rootOf( metadata );
		if ( !root ) return;
		for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
			if ( id < metadata.removed.size() && metadata.removed[id] == 3 ) continue; // returning
			bool detached = false;
			for ( int32_t node : metadata.regions.members[id] ) detached = detached || ( limen::graph::entityOf( *root, node ) && limen::graph::despawned( *root, node ) );
			if ( !detached || ::takeMembers( metadata, *root, id ) == 1 ) continue;
			size_t cursor = 0, budget = std::numeric_limits<size_t>::max();
			::bringMembers( metadata, *root, id, cursor, budget, std::chrono::steady_clock::time_point::max() );
			if ( id < metadata.removed.size() && metadata.removed[id] == 1 ) { metadata.removed[id] = 2; ++metadata.entityStats.refused; }
		}
		::stillOut( metadata );
	}

	// applied once the entity's scripts have run, bound a little after creation, or after 3 s regardless
	void giveRecords( limen::WorldRegionBehavior::State& metadata, limen::Object& root ) {
		const auto& model = limen::graph::modelOf( root );
		for ( auto it = metadata.waiting.begin(); it != metadata.waiting.end(); ) {
			const int32_t node = limen::graph::nodeOf( model, it->first );
			auto* entity = limen::graph::entityOf( root, node );
			if ( !entity ) { it = metadata.waiting.erase( it ); continue; } // taken out again before it was given
			if ( limen::graph::despawned( root, node ) ) { ++it; continue; } // detached: applied on return
			auto& object = *entity;
			auto& waiting = it->second;
			const bool late = limen::time::current - waiting.since > 3.0;
			if ( limen::record::ready( object ) || late ) {
				if ( late && !limen::record::ready( object ) ) LIMEN_MSG_WARNING( "Regions: the scripts of {} have not said what they hold in 3 s: its record is given as it is", limen::graph::nameOf( model, node ) );
				limen::record::apply( object, waiting.bytes );
				limen::record::settle( object, waiting.bytes );
				it = metadata.waiting.erase( it );
			} else ++it;
		}
	}

	struct EntityProvider : limen::region::Provider {
		limen::WorldRegionBehavior::State& metadata;
		explicit EntityProvider( limen::WorldRegionBehavior::State& metadata ) : metadata( metadata ) {}
		void load( limen::region::Id id ) override {
			if ( id < metadata.removed.size() && metadata.removed[id] == 1 ) { metadata.removed[id] = 3; metadata.bringing.emplace_back( id, 0 ); return; }
			if ( id < metadata.removed.size() ) metadata.removed[id] = 0;
			metadata.entityStreamer.loaded( id );
		}
		void unload( limen::region::Id id ) override {
			// a region with an entity that cannot be released is not retried until wanted again; its entities are frozen
			if ( auto* root = rootOf( metadata ) ) {
				if ( metadata.removed.size() <= id ) metadata.removed.resize( metadata.regions.map.size(), 0 );
				if ( metadata.removed[id] == 0 ) { metadata.removed[id] = takeMembers( metadata, *root, id ); ( metadata.removed[id] == 1 ? metadata.entityStats.taken : metadata.entityStats.refused ) += 1; }
			}
			metadata.entityStreamer.unloaded( id );
		}
	};

	// requests a region's meshes on load, marks them evictable on unload
	struct GeometryProvider : limen::region::Provider {
		limen::WorldRegionBehavior::State& metadata;
		explicit GeometryProvider( limen::WorldRegionBehavior::State& metadata ) : metadata( metadata ) {}
		void load( limen::region::Id id ) override {
			auto* root = rootOf( metadata );
			bool here = true;
			if ( root ) for ( int32_t mesh : meshesOf( metadata, *root, id ) ) {
				if ( limen::graph::requestMesh( *root, mesh ) ) here = false;
				metadata.evictRetry.erase( mesh );
			}
			if ( here ) metadata.geometry.loaded( id );
		}
		void unload( limen::region::Id id ) override {
			if ( auto* root = rootOf( metadata ) ) for ( int32_t mesh : meshesOf( metadata, *root, id ) ) metadata.evictRetry.insert( mesh );
			metadata.geometry.unloaded( id );
		}
	};

	struct ActivityProvider : limen::region::Provider {
		limen::WorldRegionBehavior::State& metadata;
		explicit ActivityProvider( limen::WorldRegionBehavior::State& metadata ) : metadata( metadata ) {}
		void load( limen::region::Id id ) override {
			freezeMembers( metadata, id, false );
			metadata.activity.loaded( id );
		}
		void unload( limen::region::Id id ) override {
			freezeMembers( metadata, id, true );
			metadata.activity.unloaded( id );
		}
	};

	struct WorldProvider : limen::region::Provider {
		limen::WorldRegionBehavior::State& metadata;
		explicit WorldProvider( limen::WorldRegionBehavior::State& metadata ) : metadata( metadata ) {}
		void load( limen::region::Id id ) override {
			++metadata.stats.loads;
			if ( metadata.settings.hide ) showMembers( metadata, id, true );
			metadata.streamer.loaded( id );
		}
		void unload( limen::region::Id id ) override {
			++metadata.stats.unloads;
			if ( metadata.settings.hide ) showMembers( metadata, id, false );
			metadata.streamer.unloaded( id );
		}
	};

	// scores of a policy for regions within `limit` of `load`; `view` of them count as `load`
	void scoresOf( const limen::WorldRegionBehavior::State& metadata, const Policy& policy, const pod::Vector3f& at, float load, float limit, limen::stl::vector<limen::region::Score>& out ) {
		limen::region::Viewpoint viewpoint; viewpoint.position = at;
		const auto& map = metadata.regions.map;
		const float slack = metadata.settings.slack;
		out.clear();
		if ( policy.hops ) { limen::region::scoreByHops( map, { viewpoint }, (uint32_t) std::ceil( limit ), out, slack ); return; }
		limen::stl::vector<limen::region::Score> one, merged;
		const bool together = !policy.alone();
		const float scale = together && metadata.settings.view > 0.0f ? load / metadata.settings.view : 1.0f;
		const auto add = [&]( float factor ) {
			limen::region::mergeScores( out, one, factor, merged );
			out = merged;
		};
		if ( policy.distance ) { limen::region::scoreByDistance( map, { viewpoint }, limit, one ); add( 1.0f ); }
		if ( policy.path ) { limen::region::scoreByPath( map, { viewpoint }, limit, one, slack ); add( 1.0f ); }
		if ( policy.view ) { limen::region::scoreByView( map, { viewpoint }, limit / scale, one, slack ); add( scale ); }
		if ( policy.pvs ) { limen::region::scoreByPvs( map, { viewpoint }, limit, one, slack ); add( 1.0f ); }
	}

	void look( limen::Object& self ) {
		auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
		const Policy policy = ::policyFor( metadata, metadata.settings.policy );
		auto& settings = metadata.streamer.settings;
		settings.load = metadata.settings.load >= 0.0f ? metadata.settings.load : defaultLoad( policy );
		settings.keep = metadata.settings.keep >= 0.0f ? metadata.settings.keep : ( metadata.settings.load >= 0.0f ? keepFor( policy, settings.load ) : defaultKeep( policy ) );
		settings.maxLoads = metadata.settings.budget;

		const auto at = viewerOf( metadata );
		limen::stl::vector<limen::region::Score> scores;
		scoresOf( metadata, policy, at, settings.load, std::max( settings.keep, settings.load ), scores );
		WorldProvider provider( metadata );
		auto plan = metadata.streamer.update( scores, provider );
		metadata.pending = plan.more;
		metadata.lastAt = at;
		metadata.viewer = metadata.regions.map.locate( at, metadata.settings.slack );

		// hidden until resident
		if ( metadata.settings.hide ) for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
			const auto state = metadata.streamer.state( id );
			if ( state == limen::region::Streamer::UNLOADED || state == limen::region::Streamer::UNLOADING ) showMembers( metadata, id, false );
		}

		// mesh ring: by default half again as far as the draws', or a portal more; requested inside, evicted past it once hidden
		if ( metadata.settings.evict ) if ( auto* root = rootOf( metadata ) ) {
			const bool own = !metadata.settings.geometry.policy.empty();
			const Policy ring = own ? ::policyFor( metadata, metadata.settings.geometry.policy ) : policy;
			auto& here = metadata.geometry.settings;
			here.load = metadata.settings.geometry.load >= 0.0f ? metadata.settings.geometry.load : ( own ? defaultLoad( ring ) : ( policy.hops ? settings.load + 1.0f : settings.load * 1.5f ) );
			here.keep = metadata.settings.geometry.keep >= 0.0f ? metadata.settings.geometry.keep : ( metadata.settings.geometry.load >= 0.0f ? keepFor( ring, here.load ) : ( own ? defaultKeep( ring ) : ( policy.hops ? settings.keep + 1.0f : settings.keep * 1.5f ) ) );
			here.maxLoads = 0;
			limen::stl::vector<limen::region::Score> wide;
			scoresOf( metadata, ring, at, here.load, std::max( here.keep, here.load ), wide );
			GeometryProvider provider( metadata );
			metadata.geometry.update( wide, provider );
			bool loading = limen::graph::loadingMeshes( *root ) > 0;
			for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				if ( metadata.geometry.state( id ) != limen::region::Streamer::LOADING ) continue;
				bool all = true;
				for ( int32_t mesh : meshesOf( metadata, *root, id ) ) if ( limen::graph::meshState( *root, mesh ) != limen::graph::MESH_RESIDENT ) { all = false; break; }
				if ( all ) metadata.geometry.loaded( id ); else loading = true;
			}
			if ( loading ) limen::graph::reload( *root );
			// eviction candidates, evicted once nothing shows them
			for ( auto it = metadata.evictRetry.begin(); it != metadata.evictRetry.end(); ) {
				limen::stl::string why;
				if ( limen::graph::canEvictMesh( *root, *it, &why ) ) { limen::graph::evictMesh( *root, *it ); it = metadata.evictRetry.erase( it ); }
				else if ( why == "shown" || why == "physics busy" ) ++it;
				else it = metadata.evictRetry.erase( it ); // not evictable, or not resident
			}
		}

		bool worldMissing = false, entitiesComing = false;
		if ( metadata.settings.stream ) if ( auto* root = rootOf( metadata ) ) {
			if ( limen::graph::worldDrawCount( *root ) != metadata.drawCount ) buildDraws( metadata, *root );
			if ( metadata.drawCount == 0 && !metadata.warnedStream && metadata.built ) {
				metadata.warnedStream = true;
				const auto& model = limen::graph::modelOf( *root );
				const char* why = model.world < 0 ? "it has no world mesh (a worldspawn's) whose draws it gives up" : "its world mesh has no cache to be read from again (it was imported from its source), so none of its draws can be given up";
				if ( metadata.settings.streaming == limen::WorldRegionBehavior::Streaming::AUTO ) { LIMEN_MSG_DEBUG_IN( Scene, "Regions: `stream` has no effect on {}: {}", model.uri, why ); } // auto applies to every scene where the renderer streams
				else { LIMEN_MSG_WARNING( "Regions: `stream` has no effect on {}: {}", model.uri, why ); }
			}
			if ( metadata.drawCount > 0 ) {
				const bool own = !metadata.settings.world.policy.empty();
				const Policy ring = own ? ::policyFor( metadata, metadata.settings.world.policy ) : policy;
				auto& here = metadata.worldStreamer.settings;
				here.load = metadata.settings.world.load >= 0.0f ? metadata.settings.world.load : ( own ? defaultLoad( ring ) : ( policy.hops ? settings.load + 1.0f : settings.load * 1.5f ) );
				here.keep = metadata.settings.world.keep >= 0.0f ? metadata.settings.world.keep : ( metadata.settings.world.load >= 0.0f ? keepFor( ring, here.load ) : ( own ? defaultKeep( ring ) : ( policy.hops ? settings.keep + 1.0f : settings.keep * 1.5f ) ) );
				here.maxLoads = 0;
				const float limit = std::max( here.keep, here.load );
				limen::stl::vector<limen::region::Score> drawScores;
				if ( metadata.regions.map.size() > 0 && ( ring.hops || ring.path || ring.view ) ) {
					limen::stl::vector<limen::region::Score> rooms;
					scoresOf( metadata, ring, at, here.load, limit, rooms );
					limen::region::scoreByOverlap( metadata.regions.map.size(), metadata.drawRooms, rooms, drawScores );
					for ( size_t draw = 0; draw < metadata.drawRooms.size(); ++draw ) if ( metadata.drawRooms[draw].empty() ) drawScores.push_back( { (limen::region::Id) draw, 0.0f } );
				} else {
					limen::region::Viewpoint viewpoint; viewpoint.position = at;
					limen::region::scoreByDistance( metadata.drawMap, { viewpoint }, limit, drawScores );
				}
				DrawProvider provider( metadata );
				metadata.worldStreamer.update( drawScores, provider );
				// resident level per draw by distance, 0 whole; never coarser inside the active ring where bodies move on it
				limen::stl::vector<float> by( metadata.drawCount, std::numeric_limits<float>::max() );
				for ( auto& score : drawScores ) by[score.id] = score.value;
				const float whole = metadata.settings.freeze ? metadata.activity.settings.load : 0.0f;
				limen::stl::vector<int8_t> levels( metadata.drawCount, -1 );
				for ( size_t draw = 0; draw < levels.size(); ++draw ) {
					const auto state = metadata.worldStreamer.state( (limen::region::Id) draw );
					if ( state != limen::region::Streamer::RESIDENT && state != limen::region::Streamer::LOADING ) continue;
					const int level = metadata.settings.world.lod ? limen::region::levelByDistance( by[draw], here.load, whole, draw < metadata.drawLevels.size() ? metadata.drawLevels[draw] : -1 ) : 0;
					levels[draw] = (int8_t) level;
				}
				metadata.drawLevels = levels;
				limen::graph::setWorldDraws( *root, levels );
			#if !LIMEN_ENV_DREAMCAST
				limen::gi::follow( *root, limen::transform::flatten( limen::scene::current().getController().getComponent<pod::Transform<>>() ).position ); // the eye in world space, as its grid is
			#endif
				if ( !limen::graph::worldDrawsApplied( *root ) ) limen::graph::reload( *root );
				worldMissing = metadata.settings.world.arrival > 0.0f && missingNear( metadata, *root, at, metadata.settings.world.arrival ) > 0;
			}
		}

		// entity ring: by default half again as far as the draws'; despawned past it, respawned on the way in
		if ( metadata.settings.despawn ) if ( auto* root = rootOf( metadata ) ) {
			const auto before = metadata.entityStats;
			if ( metadata.removed.size() < metadata.regions.map.size() ) metadata.removed.resize( metadata.regions.map.size(), 0 );
			const bool own = !metadata.settings.entities.policy.empty();
			const Policy ring = own ? ::policyFor( metadata, metadata.settings.entities.policy ) : policy;
			auto& here = metadata.entityStreamer.settings;
			here.load = metadata.settings.entities.load >= 0.0f ? metadata.settings.entities.load : ( own ? defaultLoad( ring ) : ( policy.hops ? settings.load + 1.0f : settings.load * 1.5f ) );
			here.keep = metadata.settings.entities.keep >= 0.0f ? metadata.settings.entities.keep : ( metadata.settings.entities.load >= 0.0f ? keepFor( ring, here.load ) : ( own ? defaultKeep( ring ) : ( policy.hops ? settings.keep + 1.0f : settings.keep * 1.5f ) ) );
			here.maxLoads = metadata.settings.entities.budget;
			limen::stl::vector<limen::region::Score> far;
			scoresOf( metadata, ring, at, here.load, std::max( here.keep, here.load ), far );
			EntityProvider provider( metadata );
			auto plan = metadata.entityStreamer.update( far, provider );
			metadata.pending = metadata.pending || plan.more;
			limen::stl::vector<uint8_t> wanted( metadata.regions.map.size(), 0 );
			for ( auto& score : far ) if ( score.id < wanted.size() && score.value <= here.load ) wanted[score.id] = 1;
			for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				const auto state = metadata.entityStreamer.state( id );
				if ( ( state == limen::region::Streamer::UNLOADED || state == limen::region::Streamer::UNLOADING ) && metadata.removed[id] == 0 && !wanted[id] ) provider.unload( id );
			}
			if ( !metadata.bringing.empty() ) {
				const auto began = std::chrono::steady_clock::now();
				const auto deadline = metadata.settings.entities.ms > 0.0f ? began + std::chrono::duration_cast<std::chrono::steady_clock::duration>( std::chrono::duration<double, std::milli>( metadata.settings.entities.ms ) ) : std::chrono::steady_clock::time_point::max();
				size_t budget = std::max<uint32_t>( 1, metadata.settings.entities.nodes );
				for ( auto it = metadata.bringing.begin(); it != metadata.bringing.end() && budget > 0; ) {
					if ( bringMembers( metadata, *root, it->first, it->second, budget, deadline ) ) {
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
			giveRecords( metadata, *root );
			if ( metadata.settings.debug.log && ( metadata.entityStats.taken != before.taken || metadata.entityStats.refused != before.refused || metadata.entityStats.brought != before.brought || metadata.entityStats.respawned != before.respawned ) ) {
				LIMEN_MSG_DEBUG_IN( Scene, "Regions: entities: took {} regions ({} not let go of), brought {} ({} nodes made, {} coming)", metadata.entityStats.taken - before.taken, metadata.entityStats.refused - before.refused, metadata.entityStats.brought - before.brought, metadata.entityStats.respawned - before.respawned, metadata.bringing.size() );
			}
		}

		if ( !metadata.settings.despawn && !metadata.waiting.empty() ) if ( auto* root = rootOf( metadata ) ) giveRecords( metadata, *root );

		// the viewer is held until what is wanted arrives, or 4 s pass
		bool held = worldMissing || entitiesComing;
		if ( !held ) metadata.holdGaveUp = false; // arrived
		else if ( metadata.holdGaveUp ) held = false;
		else if ( metadata.holdUid != 0 && limen::time::current - metadata.holdSince > 4.0 ) {
			LIMEN_MSG_WARNING( "Regions: what is around the viewer has not come in 4 s: it is let go" );
			metadata.holdGaveUp = true;
			held = false;
		}
		if ( metadata.settings.debug.log && ( worldMissing || entitiesComing || metadata.holdUid != 0 ) ) LIMEN_MSG_DEBUG_IN( Scene, "Regions: world missing {} entities coming {} held {} (was {})", worldMissing, entitiesComing, held, metadata.holdUid != 0 );
		holdViewer( metadata, held );
		if ( metadata.holdUid != 0 ) metadata.pending = true;

		if ( metadata.settings.freeze ) {
			const bool own = !metadata.settings.activity.policy.empty();
			const Policy ring = own ? ::policyFor( metadata, metadata.settings.activity.policy ) : policy;
			auto& alive = metadata.activity.settings;
			alive.load = metadata.settings.activity.load >= 0.0f ? metadata.settings.activity.load : ( own ? defaultLoad( ring ) : settings.load );
			alive.keep = metadata.settings.activity.keep >= 0.0f ? metadata.settings.activity.keep : ( metadata.settings.activity.load >= 0.0f ? keepFor( ring, alive.load ) : ( own ? defaultKeep( ring ) : settings.keep ) );
			alive.maxLoads = 0;
			limen::stl::vector<limen::region::Score> mine;
			if ( own || alive.load != settings.load || alive.keep != settings.keep ) scoresOf( metadata, ring, at, alive.load, std::max( alive.keep, alive.load ), mine );
			ActivityProvider provider( metadata );
			metadata.activity.update( mine.empty() && !own && alive.load == settings.load && alive.keep == settings.keep ? scores : mine, provider );
			for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				const auto state = metadata.activity.state( id );
				if ( state == limen::region::Streamer::UNLOADED || state == limen::region::Streamer::UNLOADING ) freezeMembers( metadata, id, true );
			}
		}
	}

	void drawRegions( const limen::WorldRegionBehavior::State& metadata ) {
		pod::Vector3f offset = {};
		if ( auto* root = ::rootOf( metadata ); root && root->hasComponent<pod::Transform<>>() ) offset = limen::transform::flatten( root->getComponent<pod::Transform<>>() ).position;
		auto box = [&]( const limen::region::Bounds& bounds, const pod::Vector4f& color ) {
			if ( !bounds.valid ) return;
			const pod::Vector3f lo = bounds.lo + offset, hi = bounds.hi + offset;
			const pod::Vector3f c[8] = { { lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z }, { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z } };
			static const int edges[12][2] = { {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7} };
			for ( auto& e : edges ) limen::debug::drawLine( c[e[0]], c[e[1]], color );
		};
		for ( auto id : metadata.streamer.active() ) {
			const bool here = id == metadata.viewer;
			box( metadata.regions.map.at( id ).bounds, here ? pod::Vector4f{ 1, 1, 0, 1 } : pod::Vector4f{ 0, 1, 0, 1 } );
			// the viewer room's portals
			if ( here ) for ( auto& point : metadata.regions.map.portals( id ) ) limen::debug::drawLine( point + offset, point + offset + pod::Vector3f{ 0, 2, 0 }, pod::Vector4f{ 0, 1, 1, 1 } );
		}
	}

	limen::stl::string describe( limen::Object& self, const limen::stl::vector<limen::stl::string>& arguments ) {
		auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
		limen::string::Builder out;
		auto keys = [&]( const limen::stl::vector<limen::region::Score>& scores ) {
			limen::stl::vector<uint64_t> list;
			for ( auto& score : scores ) list.push_back( metadata.regions.map.at( score.id ).key );
			std::sort( list.begin(), list.end() );
			for ( auto key : list ) out << " " << key;
		};
		if ( !arguments.empty() && arguments[0] == "kept" ) {
			// `regions kept`: the properties records would keep, those changed since load, by name
			limen::stl::map<limen::stl::string, std::pair<size_t, limen::stl::string>> names;
			size_t entities = 0, keeping = 0;
			limen::scene::current().process( [&]( limen::Entity* entity ) {
				++entities;
				const auto changed = limen::record::changedOf( entity->as<limen::Object>() );
				keeping += !changed.empty();
				for ( const auto& name : changed ) { auto& seen = names[name]; if ( !seen.first++ ) seen.second = entity->name(); }
			});
			limen::stl::string out = FMT_FORMAT( "kept entities={} of={}", keeping, entities );
			for ( const auto& [ name, seen ] : names ) out += FMT_FORMAT( "\n  {} ({}: {})", name, seen.first, seen.second );
			return out;
		}
		if ( !metadata.built ) return FMT_FORMAT( "no regions: no graph in the scene has any grounded={}", metadata.grounding.size() );
		const auto at = viewerOf( metadata );
		const auto viewer = metadata.regions.map.locate( at, metadata.settings.slack );
		if ( !arguments.empty() && arguments[0] == "compare" ) {
			// policies at the viewer: `regions compare 40 3 60 15`: path and distance metres, hops, view, path+view range
			const float metres = arguments.size() > 1 ? number( arguments[1] ) : 40.0f;
			const float portals = arguments.size() > 2 ? number( arguments[2] ) : 2.0f;
			const float seen = arguments.size() > 3 ? number( arguments[3] ) : 40.0f;
			const float walked = arguments.size() > 4 ? number( arguments[4] ) : 15.0f;
			out << "viewer=" << ( viewer == limen::region::NONE ? -1 : (long long) metadata.regions.map.at( viewer ).key ) << "\n";
			limen::stl::vector<limen::region::Score> scores;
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
			auto& scene = limen::scene::current();
			if ( !scene.hasComponent<limen::physics::World>() ) return "no physics world";
			const auto& world = scene.getComponent<limen::physics::World>();
			auto& controller = scene.getController();
			const pod::PhysicsBody* self = controller.hasComponent<pod::PhysicsBody>() ? &controller.getComponent<pod::PhysicsBody>() : NULL;
			const int rays = arguments.size() > 1 ? (int) number( arguments[1] ) : 2000;
			const float range = arguments.size() > 2 ? number( arguments[2] ) : 40.0f;
			limen::stl::vector<limen::region::Score> seen;
			limen::stl::vector<char> marked( metadata.regions.map.size(), 0 );
			size_t blocked = 0;
			for ( int i = 0; i < rays; ++i ) {
				// spiral of equal areas over the sphere
				const float y = 1.0f - 2.0f * ( i + 0.5f ) / rays, ring = std::sqrt( std::max( 0.0f, 1.0f - y * y ) ), angle = 2.399963f * i;
				const pod::Vector3f direction = { std::cos( angle ) * ring, y, std::sin( angle ) * ring };
				const auto hit = limen::physics::rayCast( pod::Ray{ at, direction }, world, self, range, pod::Collider::CATEGORY_STATIC );
				const float length = hit.hit ? std::min( hit.contact.penetration, range ) : range;
				blocked += hit.hit;
				for ( float d = 0.0f; d <= length + 0.25f; d += 0.5f ) {
					const auto id = metadata.regions.map.locate( at + direction * std::min( d, length ), 0.0f );
					if ( id != limen::region::NONE && !marked[id] ) { marked[id] = 1; seen.push_back( { id, 0.0f } ); }
				}
			}
			out << "rays=" << rays << " blocked=" << blocked << "\n" << "truth=" << seen.size() << ":"; keys( seen ); out << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "evict" ) {
			// `regions evict on|off`: on evicts far meshes; off requests every mesh back
			metadata.settings.evict = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.evict;
			size_t asked = 0;
			if ( !metadata.settings.evict ) if ( auto* root = rootOf( metadata ) ) {
				for ( int32_t mesh = 0, meshes = (int32_t) limen::graph::modelOf( *root ).meshes.size(); mesh < meshes; ++mesh ) asked += limen::graph::requestMesh( *root, mesh );
				limen::graph::reload( *root );
				metadata.evictRetry.clear();
			}
			metadata.checkTime = 0.0;
			return std::string( "evict=" ) + ( metadata.settings.evict ? "on" : "off" ) + " asked=" + std::to_string( asked );
		}
		if ( !arguments.empty() && arguments[0] == "geometry" ) {
			// `regions geometry <policy|same> [load] [keep]`: the resident mesh ring
			metadata.settings.geometry.policy = arguments.size() > 1 && arguments[1] != "same" ? arguments[1] : "";
			metadata.settings.geometry.load = arguments.size() > 2 ? number( arguments[2] ) : -1.0f;
			metadata.settings.geometry.keep = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
			metadata.checkTime = 0.0;
			return "geometry=" + ( metadata.settings.geometry.policy.empty() ? limen::stl::string( "same" ) : metadata.settings.geometry.policy );
		}
		if ( !arguments.empty() && arguments[0] == "freeze" ) {
			// `regions freeze on|off`: freeze entities of non-resident regions, or thaw all
			metadata.settings.freeze = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.freeze;
			size_t changed = 0;
			if ( !metadata.settings.freeze ) for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) changed += freezeMembers( metadata, id, false );
			metadata.checkTime = 0.0;
			return std::string( "freeze=" ) + ( metadata.settings.freeze ? "on" : "off" ) + " thawed=" + std::to_string( changed );
		}
		if ( !arguments.empty() && arguments[0] == "activity" ) {
			// `regions activity <policy|same> [load] [keep]`: the unfrozen entity ring
			metadata.settings.activity.policy = arguments.size() > 1 && arguments[1] != "same" ? arguments[1] : "";
			metadata.settings.activity.load = arguments.size() > 2 ? number( arguments[2] ) : -1.0f;
			metadata.settings.activity.keep = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
			metadata.checkTime = 0.0;
			return "activity=" + ( metadata.settings.activity.policy.empty() ? limen::stl::string( "same" ) : metadata.settings.activity.policy );
		}
		if ( !arguments.empty() && arguments[0] == "stream" ) {
			// `regions stream on|off`: draws resident by ring, or all
			metadata.settings.stream = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.stream;
			metadata.settings.streaming = metadata.settings.stream ? limen::WorldRegionBehavior::Streaming::ON : limen::WorldRegionBehavior::Streaming::OFF;
			size_t resident = 0;
			if ( !metadata.settings.stream ) if ( auto* root = rootOf( metadata ) ) {
				const size_t count = limen::graph::worldDrawCount( *root );
				limen::graph::setWorldDraws( *root, limen::stl::vector<int8_t>( count, 0 ) );
				limen::graph::reload( *root );
				resident = count;
			}
			metadata.worldStreamer = limen::region::Streamer();
			holdViewer( metadata, false );
			metadata.checkTime = 0.0;
			return std::string( "stream=" ) + ( metadata.settings.stream ? "on" : "off" ) + " asked=" + std::to_string( resident );
		}
		if ( !arguments.empty() && ( arguments[0] == "despawn" || arguments[0] == "spawn" ) ) {
			// `regions despawn|spawn <room|all>`: as entity streaming does, per `regions.entities.away`; regions_kept counts regions whose entities stayed,
			// kept counts detached entities
			auto* root = rootOf( metadata );
			if ( !root || arguments.size() < 2 ) return "usage: regions despawn|spawn <region key|all>";
			const bool gone = arguments[0] == "despawn";
			const auto here = [&]{ size_t n = 0; for ( int32_t node = 0, count = (int32_t) limen::graph::modelOf( *root ).nodes.size(); node < count; ++node ) n += limen::graph::entityOf( *root, node ) && !limen::graph::despawned( *root, node ); return n; };
			const size_t before = here();
			size_t nodes = 0, retained = 0;
			auto each = [&]( limen::region::Id id ) {
				nodes += metadata.regions.members[id].size();
				if ( gone ) { retained += takeMembers( metadata, *root, id ) != 1; return; }
				size_t cursor = 0, budget = std::numeric_limits<size_t>::max();
				bringMembers( metadata, *root, id, cursor, budget, std::chrono::steady_clock::time_point::max() );
			};
			if ( arguments[1] == "all" ) { for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) each( id ); }
			else {
				const auto id = metadata.regions.map.find( (uint64_t) std::strtoull( arguments[1].c_str(), NULL, 10 ) );
				if ( id == limen::region::NONE ) return "no such region";
				each( id );
			}
			const size_t after = here();
			const size_t entities = gone ? before - std::min( before, after ) : after - std::min( after, before );
			const bool detach = metadata.settings.entities.away == limen::WorldRegionBehavior::Away::DETACH;
			return arguments[0] + "ed nodes=" + std::to_string( nodes ) + " entities=" + std::to_string( entities ) + ( gone ? " regions_kept=" + std::to_string( retained ) : limen::stl::string() ) + " objects=" + std::to_string( limen::drawable::current().items.size() ) + ( detach || !metadata.detached.empty() ? " kept=" + std::to_string( ::detachedCount( metadata ) ) : limen::stl::string() ) + "\n";
		}
		if ( !arguments.empty() && arguments[0] == "rebuild" ) {
			// `regions rebuild`: diagnostic; rebinds everything and lays the draws out again
			if ( auto* root = rootOf( metadata ) ) limen::graph::ofHolder<limen::graph::Drawn>( *root ).stale = true;
			limen::renderer::states::rebuild = true;
			return "rebuild asked";
		}
		if ( !arguments.empty() && arguments[0] == "memory" ) {
			// `regions memory [metres]`: what eviction could give back, in MiB
			auto* root = rootOf( metadata );
			if ( !root ) return "no graph";
			auto& resources = limen::graph::ofHolder<limen::graph::Resources>( *root );
			if ( arguments.size() > 1 && arguments[1] == "images" ) {
				limen::string::Builder list;
				size_t place = 0;
				for ( auto& key : resources.images.keys ) {
					auto found = resources.images.map.find( key );
					if ( found == resources.images.map.end() ) continue;
					auto& image = found->second;
					const auto size = image.data.size;
					list << place++ << " kind=" << (int) image.kind << " texture=" << image.texture << " detail=" << (int) image.detail << " " << size.x << "x" << size.y << " " << key << "\n";
				}
				return list.str();
			}
			auto mib = []( size_t bytes ) { return FMT_FORMAT( "{:.2f}", bytes / 1048576.0 ); };
			size_t meshBytes = 0, bvhBytes = 0, worldBvh = 0, worldVertex = 0, worldIndex = 0, triangles = 0, resident = 0;
			const auto& model = limen::graph::modelOf( *root );
			const int32_t world = model.world;
			const int32_t worldMesh = 0 <= world && world < (int32_t) model.nodes.size() ? model.nodes[world].mesh : -1;
			auto bvhSize = []( const pod::BVH& bvh ) { return bvh.indices.size() * sizeof( pod::BVH::index_t ) + bvh.nodes.size() * sizeof( pod::BVH::Node ) + bvh.flatNodes.size() * sizeof( pod::BVH::FlatNode ) + bvh.bounds.size() * sizeof( pod::AABB ) + bvh.qBounds.size() * sizeof( pod::qAABB ); };
			for ( int32_t i = 0; i < (int32_t) model.meshes.size(); ++i ) {
				auto found = resources.meshes.map.find( model.meshes[i] );
				if ( found != resources.meshes.map.end() ) {
					size_t bytes = 0;
					for ( auto& buffer : found->second.buffers ) bytes += buffer.size();
					meshBytes += bytes;
					if ( i == worldMesh ) {
						auto& mesh = found->second;
						for ( auto& attribute : mesh.vertex.attributes ) if ( attribute.buffer < mesh.buffers.size() ) worldVertex += mesh.buffers[attribute.buffer].size();
						for ( auto& attribute : mesh.index.attributes ) if ( attribute.buffer < mesh.buffers.size() ) worldIndex += mesh.buffers[attribute.buffer].size();
						auto drawn = resources.primitives.map.find( model.meshes[i] );
						if ( drawn != resources.primitives.map.end() ) for ( auto& primitive : drawn->second ) { triangles += primitive.lod.levels[0].indices; resident += primitive.drawCommand.indices; }
					}
				}
				auto bvh = resources.bvhs.map.find( model.meshes[i] );
				if ( bvh != resources.bvhs.map.end() ) { const size_t bytes = bvhSize( bvh->second ); bvhBytes += bytes; if ( i == worldMesh ) worldBvh = bytes; }
			}
			limen::stl::unordered_set<limen::stl::string> names( model.images.begin(), model.images.end() );
			const size_t count = names.size();
			limen::stl::unordered_map<limen::stl::string, uint8_t> state;
			const auto slots = limen::graph::textureSlots( resources );
			auto touch = [&]( int32_t place, bool visible, bool cube ) {
				const auto key = limen::graph::imageOf( resources, slots, place, cube );
				if ( key.empty() ) return;
				auto& s = state[key];
				if ( visible ) s = 2; else if ( s == 0 ) s = 1;
			};
			const bool ring = arguments.size() > 1;
			const float metres = ring ? number( arguments[1] ) : 0.0f;
			pod::Vector3f local = at;
			if ( ring && 0 <= world && world < (int32_t) model.nodes.size() ) local = limen::matrix::multiply( limen::matrix::inverse( limen::graph::placeOf( model, world ) ), at, 1.0f );
			size_t outDraws = 0, worldDraws = 0;
			for ( const auto& node : model.nodes ) {
				if ( node.mesh < 0 || node.mesh >= (int32_t) model.meshes.size() ) continue;
				auto drawn = resources.primitives.map.find( model.meshes[node.mesh] );
				if ( drawn == resources.primitives.map.end() ) continue;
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
					if ( id < 0 || id >= (int32_t) resources.materials.keys.size() ) continue;
					auto material = resources.materials.map.find( resources.materials.keys[id] );
					if ( material == resources.materials.map.end() ) continue;
					for ( int32_t texture : { material->second.indexAlbedo, material->second.indexNormal, material->second.indexEmissive, material->second.indexOcclusion, material->second.indexMetallicRoughness, material->second.indexTransmission } ) touch( texture, visible, false );
					touch( material->second.indexCubemap, visible, true );
				}
			}
			size_t cpu = 0, gpu = 0, onlyOut = 0, onlyOutCpu = 0, onlyOutGpu = 0, aliased = 0, resident2D = 0, missing = 0;
			limen::stl::string missingNames;
			for ( auto& key : names ) {
				auto image = resources.images.map.find( key );
				if ( image == resources.images.map.end() ) continue;
				const auto found = state.find( key );
				const uint8_t use = found == state.end() ? 0 : found->second;
				const size_t pixels = image->second.data.pixels.size();
				// GPU size: pixels at its loaded detail plus a third for mips; a non-resident one aliases the empty image of its kind
				const bool resident = image->second.texture != 0;
				size_t onGpu = 0;
				if ( resident ) { const auto size = image->second.data.size; onGpu = ( (size_t) size.x * size.y * 4 >> ( 2 * image->second.detail ) ); onGpu += onGpu / 3; ++resident2D; }
				else ++aliased;
				cpu += pixels; gpu += onGpu;
				if ( use == 2 && !resident ) { ++missing; if ( missingNames.size() < 240 ) missingNames += " " + key; }
				if ( use == 1 ) { ++onlyOut; onlyOutCpu += pixels; onlyOutGpu += onGpu; }
			}
			limen::string::Builder out;
			if ( ring ) out << "ring " << metres << " m: " << outDraws << " of " << worldDraws << " world draws are out\n";
			out << "meshes: " << model.meshes.size() << " buffers " << mib( meshBytes ) << " MiB | world mesh: vertex " << mib( worldVertex ) << " index " << mib( worldIndex ) << " | its draws' triangles resident " << resident << " of " << triangles
				<< " (" << ( triangles ? 100.0 * resident / triangles : 100.0 ) << "%) = about " << mib( (size_t) ( ( worldVertex + worldIndex ) * ( triangles ? (double) resident / triangles : 1.0 ) ) ) << " MiB of it needed now\n";
			const auto& streams = root->getComponent<limen::graph::Streaming>();
			out << "texture streaming: enabled=" << streams.enabled << " textures=" << streams.textures << " every=" << streams.every << " s, hash=" << ( streams.hash != 0 ) << "\n";
			{
				size_t drawn = 0, whole = 0;
				for ( int32_t i = 0; i < (int32_t) model.meshes.size(); ++i ) {
					if ( i == worldMesh ) continue;
					auto prims = resources.primitives.map.find( model.meshes[i] );
					if ( prims == resources.primitives.map.end() || prims->second.empty() ) continue;
					size_t each = 0; // drawables using it
					for ( auto& item : limen::drawable::current().items ) each += item.entity && item.entity->getComponent<pod::Drawable>().key == model.meshes[i];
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
			auto* root = rootOf( metadata );
			if ( !root ) return "no graph";
			const auto& model = limen::graph::modelOf( *root );
			limen::stl::map<limen::stl::string, size_t> sets, namesBy;
			size_t entities = 0, withBody = 0, withGraphic = 0, withLights = 0;
			for ( auto& list : metadata.regions.members ) for ( int32_t node : list ) {
				auto* spawned = node < (int32_t) model.nodes.size() ? limen::graph::entityOf( *root, node ) : NULL;
				if ( !spawned || limen::graph::despawned( *root, node ) ) continue;
				auto& entity = *spawned;
				++entities;
				limen::stl::string set;
				for ( auto& behavior : entity.getBehaviors() ) { const auto name = behavior.type.name(); const limen::stl::string full( name.begin(), name.end() ); set += full.substr( 0, full.find( "::State" ) ) + " "; }
				++sets[set];
				const auto& name = limen::graph::nameOf( model, node );
				withBody += entity.hasComponent<pod::PhysicsBody>(); withGraphic += entity.hasComponent<pod::Drawable>() && entity.getComponent<pod::Drawable>().drawn; withLights += name.rfind( "light", 0 ) == 0;
				++namesBy[name.substr( 0, name.find( '_' ) )];
			}
			out << "entities=" << entities << " with_body=" << withBody << " with_graphic=" << withGraphic << " light_nodes=" << withLights << "\n";
			for ( auto& [set, count] : sets ) out << count << " x [ " << set << "]\n";
			size_t shown = 0;
			for ( auto& [name, count] : namesBy ) if ( shown++ < 14 ) out << "  " << name << " " << count << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "entities" ) {
			// `regions entities [on|off]`: each entity's record kind: pristine, dirty, or why it cannot be released
			// `regions entities ring <policy|same> [load] [keep] [budget] [nodes] [ms]`, `regions entities away <destroy|detach>`
			if ( arguments.size() > 1 && ( arguments[1] == "on" || arguments[1] == "off" ) ) {
				metadata.settings.despawn = arguments[1] == "on";
				metadata.checkTime = 0.0;
				return std::string( "despawn=" ) + ( metadata.settings.despawn ? "on" : "off" );
			}
			if ( arguments.size() > 2 && arguments[1] == "away" ) {
				const auto why = limen::property::set( self, "regions.entities.away", ext::json::Value( arguments[2] ) );
				return why.empty() ? "entities away=" + arguments[2] + " kept=" + std::to_string( ::detachedCount( metadata ) ) : why;
			}
			if ( arguments.size() > 1 && arguments[1] == "ring" ) {
				metadata.settings.entities.policy = arguments.size() > 2 && arguments[2] != "same" ? arguments[2] : "";
				metadata.settings.entities.load = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
				metadata.settings.entities.keep = arguments.size() > 4 ? number( arguments[4] ) : -1.0f;
				metadata.settings.entities.budget = arguments.size() > 5 ? (uint32_t) number( arguments[5] ) : 1;
				if ( arguments.size() > 6 ) metadata.settings.entities.nodes = (uint32_t) number( arguments[6] );
				if ( arguments.size() > 7 ) metadata.settings.entities.ms = number( arguments[7] );
				metadata.checkTime = 0.0;
				return "entities ring=" + ( metadata.settings.entities.policy.empty() ? limen::stl::string( "same" ) : metadata.settings.entities.policy );
			}
			auto* root = rootOf( metadata );
			if ( !root ) return "no graph";
			size_t counts[3] = {}, bytes = 0, regionsClean = 0;
			limen::stl::map<limen::stl::string, size_t> reasons;
			for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				bool clean = true;
				for ( int32_t node : metadata.regions.members[id] ) {
					auto* spawned = node < (int32_t) limen::graph::modelOf( *root ).nodes.size() ? limen::graph::entityOf( *root, node ) : NULL;
					if ( !spawned || limen::graph::despawned( *root, node ) ) continue;
					auto& entity = *spawned;
					auto capture = limen::record::capture( entity, ::placedAt( entity ) );
					if ( limen::object::persists( entity ) ) capture.kind = limen::record::Kind::COMPLEX, capture.why = "persists";
					++counts[(int) capture.kind]; bytes += capture.bytes.size();
					if ( capture.kind == limen::record::Kind::COMPLEX ) { clean = false; ++reasons[capture.why]; }
				}
				regionsClean += clean;
			}
			out << "entities: pristine=" << counts[0] << " dirty=" << counts[1] << " complex=" << counts[2] << " | record bytes=" << bytes << " | regions with none that cannot be let go of: " << regionsClean << " of " << metadata.regions.map.size() << "\n";
			for ( auto& [why, count] : reasons ) out << "  " << count << " x " << why << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "arrival" ) {
			// `regions arrival <metres>`: hold the viewer while a wanted draw within that range is missing; 0 off
			if ( arguments.size() > 1 ) metadata.settings.world.arrival = number( arguments[1] );
			size_t wanted = 0, missing = 0;
			if ( auto* root = rootOf( metadata ) ) missing = missingNear( metadata, *root, at, metadata.settings.world.arrival, &wanted );
			auto& scene = limen::scene::current();
			return "arrival=" + FMT_FORMAT( "{:f}", metadata.settings.world.arrival ) + " wanted_near=" + std::to_string( wanted ) + " missing=" + std::to_string( missing ) + " body=" + ( scene.getController().uid() != scene.uid() && scene.getController().hasComponent<pod::PhysicsBody>() ? "yes" : "no" ) + " held=" + ( metadata.holdUid != 0 ? "yes" : "no" );
		}
		if ( !arguments.empty() && arguments[0] == "draws" ) {
			// `regions draws [metres]`: world mesh draws near the viewer, in memory or not
			const float metres = arguments.size() > 1 ? number( arguments[1] ) : 10.0f;
			for ( limen::region::Id id = 0; id < metadata.drawMap.size(); ++id ) {
				const auto& bounds = metadata.drawMap.at( id ).bounds;
				const float away = bounds.distance( at );
				if ( away > metres ) continue;
				const auto state = metadata.worldStreamer.state( id );
				out << ( state == limen::region::Streamer::RESIDENT ? "in " : "OUT" ) << " draw " << id << " " << away << "m box " << bounds.lo.x << "," << bounds.lo.y << "," << bounds.lo.z << " " << bounds.hi.x << "," << bounds.hi.y << "," << bounds.hi.z << " rooms:";
				for ( auto room : metadata.drawRooms[id] ) out << " " << metadata.regions.map.at( room ).key;
				out << "\n";
			}
			out << "viewer room " << ( viewer == limen::region::NONE ? -1 : (long long) metadata.regions.map.at( viewer ).key ) << "\n";
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "world" ) {
			metadata.settings.world.policy = arguments.size() > 1 && arguments[1] != "same" ? arguments[1] : "";
			metadata.settings.world.load = arguments.size() > 2 ? number( arguments[2] ) : -1.0f;
			metadata.settings.world.keep = arguments.size() > 3 ? number( arguments[3] ) : -1.0f;
			metadata.settings.world.lod = arguments.size() > 4 && arguments[4] == "lod";
			metadata.checkTime = 0.0;
			return "world=" + ( metadata.settings.world.policy.empty() ? limen::stl::string( "same" ) : metadata.settings.world.policy ) + ( metadata.settings.world.lod ? " lod" : "" );
		}
		if ( !arguments.empty() && arguments[0] == "hide" ) {
			// `regions hide on|off`: on hides non-resident draws, off shows all
			metadata.settings.hide = arguments.size() > 1 ? arguments[1] == "on" : !metadata.settings.hide;
			size_t changed = 0;
			if ( !metadata.settings.hide ) for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) changed += showMembers( metadata, id, true );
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
			for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
				const auto& region = metadata.regions.map.at( id );
				out << region.key << " " << region.bounds.lo.x << " " << region.bounds.lo.y << " " << region.bounds.lo.z << " " << region.bounds.hi.x << " " << region.bounds.hi.y << " " << region.bounds.hi.z << " " << metadata.regions.members[id].size() << " :";
				const auto& next = metadata.regions.map.neighbours( id ); const auto& at = metadata.regions.map.portals( id );
				for ( size_t i = 0; i < next.size(); ++i ) out << " " << metadata.regions.map.at( next[i] ).key << "@" << at[i].x << "," << at[i].y << "," << at[i].z;
				out << "\n";
			}
			return out.str();
		}
		if ( !arguments.empty() && arguments[0] == "check" ) {
			size_t members = 0, inside = 0, outside = 0, loose = 0, regionsOutside = 0;
			float farthest = 0.0f; size_t over1m = 0;
			if ( auto* found = ::rootOf( metadata ) ) {
				auto& root = *found;
				const auto& model = limen::graph::modelOf( root );
				for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) {
					size_t before = outside;
					for ( int32_t node : metadata.regions.members[id] ) {
						++members;
						auto* entity = limen::graph::despawned( root, node ) ? NULL : limen::graph::entityOf( root, node ); // in the scene
						const pod::Vector3f where = entity && entity->hasComponent<pod::Transform<>>() ? limen::transform::flatten( entity->getComponent<pod::Transform<>>() ).position : limen::transform::fromMatrix( limen::graph::placeOf( model, node ) ).position;
						const float distance = metadata.regions.map.at( id ).bounds.distance( where );
						( distance <= 0.05f ? inside : outside )++;
						farthest = std::max( farthest, distance ); over1m += distance > 1.0f;
					}
					regionsOutside += outside != before;
				}
				for ( size_t node = 0, count = model.nodes.size(); node < count; ++node ) loose += metadata.regions.regionOf[node] == limen::region::NONE;
			}
			size_t sized = 0, ends = 0; float widest = 0.0f, total = 0.0f;
			for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) for ( float radius : metadata.regions.map.radii( id ) ) { ++ends; if ( radius > 0.0f ) { ++sized; total += radius; widest = std::max( widest, radius ); } }
			out << "portal_ends=" << ends << " with_radius=" << sized << " mean_radius=" << ( sized ? total / sized : 0.0f ) << " widest=" << widest << " ";
			out << "regions=" << metadata.regions.map.size() << " members=" << members << " inside=" << inside << " outside=" << outside << " in_regions=" << regionsOutside << " farthest=" << farthest << " over_1m=" << over1m << " nodes_in_no_region=" << loose << " unresolved=" << metadata.regions.unresolved << " one_sided=" << metadata.regions.oneSided << "\n";
			return out.str();
		}
		size_t portals = 0;
		for ( limen::region::Id id = 0; id < metadata.regions.map.size(); ++id ) portals += metadata.regions.map.neighbours( id ).size();
		out << "policy=" << metadata.settings.policy << " load=" << metadata.streamer.settings.load << " keep=" << metadata.streamer.settings.keep << " regions=" << metadata.regions.map.size() << " portals=" << portals / 2 << " unresolved=" << metadata.regions.unresolved
			<< " resident=" << metadata.streamer.count( limen::region::Streamer::RESIDENT ) << " viewer=" << ( viewer == limen::region::NONE ? -1 : (long long) metadata.regions.map.at( viewer ).key ) << " loads=" << metadata.stats.loads << " unloads=" << metadata.stats.unloads << " evict=" << ( metadata.settings.evict ? "on" : "off" ) << " evicted=" << ( [&]{ auto* root = rootOf( metadata ); return root ? limen::graph::evictedMeshes( *root ) : (size_t) 0; }() ) << " loading=" << ( [&]{ auto* root = rootOf( metadata ); return root ? limen::graph::loadingMeshes( *root ) : (size_t) 0; }() ) << " evicted_kib=" << ( [&]{ auto* root = rootOf( metadata ); return root ? limen::graph::evictedBytes( *root ) / 1024 : (size_t) 0; }() ) << " freeze=" << ( metadata.settings.freeze ? "on" : "off" ) << " frozen=" << ( [&]{ auto* root = rootOf( metadata ); size_t n = 0; if ( root ) { for ( auto& list : metadata.regions.members ) for ( int32_t node : list ) if ( auto* entity = limen::graph::entityOf( *root, node ) ) n += entity->frozen(); } return n; }() ) << " despawn=" << ( metadata.settings.despawn ? "on" : "off" ) << " taken=" << metadata.entityStats.taken << "/" << metadata.entityStats.refused << " brought=" << metadata.entityStats.brought << " bringing=" << metadata.bringing.size() << " made=" << metadata.entityStats.respawned << " bring_ms=" << metadata.entityStats.worst << "/" << metadata.entityStats.total << " node_ms=" << metadata.entityStats.worstNode << " node=" << metadata.entityStats.worstName << " records=" << metadata.records.size() << " waiting=" << metadata.waiting.size() << " away=" << ( metadata.settings.entities.away == limen::WorldRegionBehavior::Away::DETACH ? "detach" : "destroy" ) << " kept=" << ::detachedCount( metadata ) << " stream=" << ( metadata.settings.stream ? "on" : "off" ) << " draws=" << ( [&]{ auto* root = rootOf( metadata ); return root ? limen::graph::worldDrawsResident( *root ) : (size_t) 0; }() ) << "/" << metadata.drawCount << " orphans=" << metadata.orphans << " hide=" << ( metadata.settings.hide ? "on" : "off" ) << " hidden=" << ( [&]{ auto* root = rootOf( metadata ); return root ? limen::graph::hiddenCount( limen::graph::ofHolder<limen::graph::Drawn>( *root ) ) : (size_t) 0; }() ) << " grounded=" << metadata.grounding.size() << "\n";
		limen::stl::vector<limen::region::Score> resident;
		for ( auto id : metadata.streamer.active() ) resident.push_back( { id, 0.0f } );
		out << "resident:"; keys( resident ); out << "\n";
		return out.str();
	}
}

void limen::WorldRegionBehavior::initialize( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();

	limen::description::load( self, metadata );

	limen::WorldRegionBehavior::loaded( metadata );

	instances().push_back( &self );
	static bool commanded = false;
	if ( !commanded ) {
		commanded = true;
		limen::console::registerCommand( "regions", "The world regions kept resident: `regions` (what is resident), `regions compare [metres] [portals] [view] [walked]` (the policies, at where the viewer is), `regions list`, `regions check`, `regions truth [rays] [range]` (what rays see), `regions policy <distance|hops|path|view|pvs|path+view> [load] [keep]`, `regions hide [on|off]`, `regions evict [on|off]`, `regions geometry <policy|same> [load] [keep]`, `regions stream [on|off]`, `regions world <policy|same> [load] [keep] [lod]`, `regions draws [metres]`, `regions arrival [metres]`, `regions members`, `regions kept` (what records of the scene's entities would keep of their properties), `regions despawn|spawn <region key|all>`, `regions entities [on|off|ring ...|away <destroy|detach>]`, `regions freeze [on|off]`, `regions activity <policy|same> [load] [keep]`", []( const limen::stl::vector<limen::stl::string>& arguments ) -> limen::stl::string {
			if ( instances().empty() ) return "no world region behavior in the scene";
			return describe( *instances().front(), arguments );
		});
	}
	// detached entities go with it; on scene unload the scene is still whole here
	this->addHook( "entity:Destroy.%UID%", [&](){ ::letGo( metadata ); });
}
// the rings about the viewer, every `cooldown`
static void lookAround( limen::Object& self ) {
	auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	auto& scene = limen::scene::current();
	if ( scene.getController().uid() == scene.uid() ) return; // nobody to look from yet

	const double now = limen::time::current;
	if ( metadata.built && ( metadata.settings.stream || metadata.settings.despawn ) && metadata.settings.world.arrival > 0.0f && limen::vector::norm( viewerOf( metadata ) - metadata.lastAt ) > metadata.settings.world.arrival ) metadata.checkTime = 0.0;
	if ( metadata.checkTime > now ) {
		if ( metadata.built && metadata.settings.debug.draw ) drawRegions( metadata );
		return;
	}
	metadata.checkTime = now + ( metadata.pending ? 0.0 : metadata.settings.cooldown );
	// a loaded save's records, applied whatever the settings
	if ( !metadata.waiting.empty() ) if ( auto* root = rootOf( metadata ) ) { giveRecords( metadata, *root ); if ( !metadata.waiting.empty() ) metadata.checkTime = now; }
	// every scene has it; with nothing on there is nothing to do
	const auto& on = metadata.settings;
	const bool layered = on.stream || on.hide || on.evict || on.freeze || on.despawn || on.debug.draw;
	if ( !layered && !( on.cull && limen::renderer::takesSeen() ) ) return;
	findRegions( self );
	if ( !metadata.built ) { metadata.checkTime = now + std::max( metadata.settings.cooldown, 2.0f ); return; } // no regions yet: retried now and then
	if ( !layered ) return; // (found for what the views see alone)
	look( self );
	if ( metadata.settings.debug.draw ) drawRegions( metadata );
}
void limen::WorldRegionBehavior::seen( limen::Object& self, const pod::Vector3f& eye, const limen::renderer::ViewPortals& portals, limen::renderer::ViewSeen& out ) {
	const auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	out.version = 0; out.lo = out.hi = NULL; out.words = out.eyes = 0;
	if ( !metadata.settings.cull || !metadata.built || !metadata.boxes.version ) return;
	const auto& map = metadata.regions.map;
	const auto& boxes = metadata.boxes;
	out.version = boxes.version; out.lo = &boxes.lo; out.hi = &boxes.hi;
	out.words = (uint32_t) ( ( boxes.region.size() + 31 ) / 32 );
	out.eyes = 1 + std::min( portals.count, limen::renderer::ViewPortals::MAX );
	out.bits.assign( (size_t) out.words * out.eyes, 0u );
	static limen::stl::vector<uint32_t> bits;
	// (by box: each its region's)
	const auto put = [&]( uint32_t at, const pod::Vector3f* points, size_t count ) {
		uint32_t* eye = out.bits.data() + (size_t) at * out.words;
		if ( !limen::region::seenFrom( map, points, count, bits ) ) { std::fill( eye, eye + out.words, ~0u ); return; } // (it cannot say: all of it)
		for ( size_t k = 0; k < boxes.region.size(); ++k ) {
			const limen::region::Id id = boxes.region[k];
			if ( ( bits[id >> 5] >> ( id & 31 ) ) & 1u ) eye[k >> 5] |= 1u << ( k & 31 );
		}
	};
	put( 0, &eye, 1 );
	// a view through portals: from the corners of where it comes out, a little past them into what is there (its opening's corners pushed back through
	// it, carried there by the pair)
	constexpr float PAST = 0.0254f; // (Source's: a unit)
	for ( uint32_t k = 0; k + 1 < out.eyes; ++k ) {
		const auto& v = portals.views[k];
		const pod::Matrix4f there = limen::matrix::inverse( v.back );
		const pod::Vector3f centre = { v.centre.x, v.centre.y, v.centre.z }, right = { v.right.x, v.right.y, v.right.z }, up = { v.up.x, v.up.y, v.up.z }, normal = { v.normal.x, v.normal.y, v.normal.z };
		pod::Vector3f corners[4];
		for ( int c = 0; c < 4; ++c ) {
			const pod::Vector3f p = centre + right * ( c & 1 ? 1.0f : -1.0f ) + up * ( c & 2 ? 1.0f : -1.0f ) - normal * PAST;
			const pod::Vector4f q = limen::matrix::multiply( there, pod::Vector4f{ p.x, p.y, p.z, 1.0f } );
			corners[c] = { q.x, q.y, q.z };
		}
		put( k + 1, corners, 4 );
	}
}
void limen::WorldRegionBehavior::tick( limen::Object& self ) {
	::lookAround( self );
	// after the look, before the step: what lost its ground in it is frozen before it would fall; streamed or not, what is held is let go as its ground comes
	const auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	if ( metadata.settings.stream || !metadata.grounding.empty() ) limen::WorldRegionBehavior::settle( self );
}
void limen::WorldRegionBehavior::render( limen::Object& self ){}
void limen::WorldRegionBehavior::destroy( limen::Object& self ){
	::letGo( this->getComponent<limen::WorldRegionBehavior::State>() ); // destroyed without removal first: detached entities go now
	::ungrounded( this->getComponent<limen::WorldRegionBehavior::State>() ); // what it held for its ground goes on as it is
	holdViewer( this->getComponent<limen::WorldRegionBehavior::State>(), false ); // nobody is left to let it go
	auto& list = instances();
	list.erase( std::remove( list.begin(), list.end(), &self ), list.end() );
}
const limen::property::Table& limen::WorldRegionBehavior::State::properties() {
	using Self = limen::WorldRegionBehavior::State;
	static const auto table = limen::property::table<Self>( "regions", {
		LIMEN_PROPERTY( settings.policy, "regions.policy", "distance, hops, path, view, pvs, joined by +; auto = world's" ),
		LIMEN_PROPERTY( settings.load, "regions.load", "load range, metres or portals; -1 = policy's" ),
		LIMEN_PROPERTY( settings.keep, "regions.keep", "keep range; -1 = policy's" ),
		LIMEN_PROPERTY( settings.slack, "regions.slack", "region boundary slack, metres" ).min( 0 ),
		LIMEN_PROPERTY( settings.view, "regions.view", "seen regions count as this far, metres" ).min( 0 ),
		LIMEN_PROPERTY( settings.cooldown, "regions.cooldown", "seconds between checks" ).min( 0 ),
		LIMEN_PROPERTY( settings.budget, "regions.budget", "regions loaded per check; 0 = all" ),
		LIMEN_PROPERTY( settings.hide, "regions.hide", "hide unkept regions" ),
		LIMEN_PROPERTY( settings.cull, "regions.cull", "views leave out what the world's visibility says they cannot see" ),
		LIMEN_PROPERTY( settings.freeze, "regions.freeze", "freeze inactive regions" ),
		LIMEN_PROPERTY( settings.evict, "regions.evict", "evict far regions' meshes" ),
		LIMEN_PROPERTY( settings.despawn, "regions.despawn", "despawn far entities, restore later" ),
		LIMEN_PROPERTY( settings.streaming, "regions.stream", "stream world draws; auto = renderer's" ).effects( STREAM ),
		LIMEN_PROPERTY( settings.entities.policy, "regions.entities.policy", "entity ring; none = regions.policy" ),
		LIMEN_PROPERTY( settings.entities.load, "regions.entities.load", "entity load range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.entities.keep, "regions.entities.keep", "entity keep range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.entities.budget, "regions.entities.budget", "regions with entities loaded per check" ),
		LIMEN_PROPERTY( settings.entities.nodes, "regions.entities.nodes", "entities respawned per check (min 1)" ),
		LIMEN_PROPERTY( settings.entities.ms, "regions.entities.ms", "ms per check; 0 = unlimited" ).min( 0 ),
		LIMEN_PROPERTY( settings.entities.away, "regions.entities.away", "far entities destroyed (recorded, made again) or kept detached (put back)" ).named( { { "destroy", (int64_t) Away::DESTROY }, { "detach", (int64_t) Away::DETACH } } ).effects( AWAY ),
		LIMEN_PROPERTY( settings.world.policy, "regions.world.policy", "world draw ring; none = regions.policy" ),
		LIMEN_PROPERTY( settings.world.load, "regions.world.load", "world draw load range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.world.keep, "regions.world.keep", "world draw keep range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.world.lod, "regions.world.lod", "coarser LOD for far draws" ),
		LIMEN_PROPERTY( settings.world.arrival, "regions.world.arrival", "wait for draws within this, metres; 0 = off" ).min( 0 ),
		LIMEN_PROPERTY( settings.geometry.policy, "regions.geometry.policy", "mesh ring; none = regions.policy" ),
		LIMEN_PROPERTY( settings.geometry.load, "regions.geometry.load", "mesh load range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.geometry.keep, "regions.geometry.keep", "mesh keep range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.activity.policy, "regions.activity.policy", "activity ring; none = regions.policy" ),
		LIMEN_PROPERTY( settings.activity.load, "regions.activity.load", "active range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.activity.keep, "regions.activity.keep", "kept-active range; -1 = ring's" ),
		LIMEN_PROPERTY( settings.debug.draw, "regions.debug.draw", "draw regions" ),
		LIMEN_PROPERTY( settings.debug.log, "regions.debug.log", "log activity" ),
	} );
	return table;
}
namespace {
	// resolves `streaming` for this renderer
	void streamed( limen::WorldRegionBehavior::State& metadata ) {
		using Streaming = limen::WorldRegionBehavior::Streaming;
		metadata.settings.stream = metadata.settings.streaming == Streaming::AUTO ? limen::renderer::caps().streams : metadata.settings.streaming == Streaming::ON;
	}
	// re-resolves streaming, drops detached entities when switched to destroy, and looks again
	void changed( limen::Entity& self, const limen::property::Property& property ) {
		auto& metadata = self.getComponent<limen::WorldRegionBehavior::State>();
		if ( property.changes & limen::WorldRegionBehavior::STREAM ) ::streamed( metadata );
		if ( ( property.changes & limen::WorldRegionBehavior::AWAY ) && metadata.settings.entities.away == limen::WorldRegionBehavior::Away::DESTROY ) ::dropDetached( metadata );
		metadata.checkTime = 0.0;
	}
	static limen::init::Registration worldRegionProperties( []{ limen::property::bind<limen::WorldRegionBehavior::State>( ::changed ); } );
}

uint8_t limen::WorldRegionBehavior::despawn( limen::Object& self, limen::region::Id id ) {
	auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	auto* root = ::rootOf( metadata );
	return root && id < metadata.regions.members.size() ? ::takeMembers( metadata, *root, id ) : 0;
}
size_t limen::WorldRegionBehavior::spawn( limen::Object& self, limen::region::Id id ) {
	auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	auto* root = ::rootOf( metadata );
	if ( !root || id >= metadata.regions.members.size() ) return 0;
	const size_t before = metadata.entityStats.respawned;
	size_t cursor = 0, budget = std::numeric_limits<size_t>::max();
	::bringMembers( metadata, *root, id, cursor, budget, std::chrono::steady_clock::time_point::max() );
	return metadata.entityStats.respawned - before;
}
limen::Object* limen::WorldRegionBehavior::rootOf( limen::Object& self ) {
	return ::rootOf( this->getComponent<limen::WorldRegionBehavior::State>() );
}
limen::record::Capture limen::WorldRegionBehavior::recordOf( limen::Object& self, int32_t node ) {
	auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	limen::record::Capture capture;
	capture.kind = limen::record::Kind::PRISTINE;
	auto* root = ::rootOf( metadata );
	if ( !root || node < 0 || node >= (int32_t) limen::graph::modelOf( *root ).nodes.size() ) return capture;
	const auto key = limen::graph::keyOf( limen::graph::modelOf( *root ), node );
	auto* entity = limen::graph::entityOf( *root, node );
	const bool in = entity && !limen::graph::despawned( *root, node );
	// one waiting for its scripts, or kept while it is away: as it was taken; else as it is, in or detached
	if ( const auto waiting = metadata.waiting.find( key ); waiting != metadata.waiting.end() ) capture.bytes = waiting->second.bytes;
	else if ( const auto kept = metadata.records.find( key ); kept != metadata.records.end() && !in ) capture.bytes = kept->second;
	else if ( entity ) capture = limen::record::capture( *entity, ::placedAt( *entity ) );
	if ( capture.kind == limen::record::Kind::COMPLEX ) return capture;
	// plus what was sent to it while away
	if ( !in ) if ( auto* state = limen::io::stateOf( *root ) ) {
		limen::record::Writer mail;
		if ( limen::io::packMail( *state, limen::io::idOf( *root, node ), mail ) ) capture.bytes = limen::record::withSection( capture.bytes, limen::io::section(), mail.data() );
	}
	capture.kind = capture.bytes.empty() ? limen::record::Kind::PRISTINE : limen::record::Kind::DIRTY;
	return capture;
}
bool limen::WorldRegionBehavior::keep( limen::Object& self, int32_t node, const limen::stl::vector<uint8_t>& bytes ) {
	auto& metadata = this->getComponent<limen::WorldRegionBehavior::State>();
	auto* root = ::rootOf( metadata );
	if ( !root || node < 0 || node >= (int32_t) limen::graph::modelOf( *root ).nodes.size() ) return false;
	if ( limen::graph::entityOf( *root, node ) && !limen::graph::despawned( *root, node ) ) return false; // in: the save gives it
	const auto key = limen::graph::keyOf( limen::graph::modelOf( *root ), node );
	metadata.waiting.erase( key );
	metadata.records[key] = bytes;
	return true;
}
#undef this

void limen::WorldRegionBehavior::loaded( limen::WorldRegionBehavior::State& m ) {
	::streamed( m );
}
