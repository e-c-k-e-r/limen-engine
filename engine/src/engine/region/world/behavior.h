#pragma once

#include <limen/config.h>
#include <limen/ext/ext.h>
#include <limen/engine/entity/entity.h>
#include <limen/engine/scene/scene.h>
#include <limen/utils/math/vector.h>
#include <limen/engine/region/graph.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/engine/property/property.h>
#include <limen/engine/record/entity.h>
#include <limen/utils/renderer/backend.h>

namespace limen {
	namespace WorldRegionBehavior {
		// `regions.stream`: true, false, or "auto", which streams where limen::renderer::caps().streams: the Dreamcast, GL
		enum class Streaming : uint8_t { OFF, ON, AUTO };
		// `regions.entities.away`: destroy records what differs from their description and respawns them on return;
		// detach keeps them alive out of the scene and puts them back as they were, trading memory for no respawn
		enum class Away : uint8_t { DESTROY, DETACH };
		// property change effects
		enum Changes : uint32_t { STREAM = 1, AWAY = 2 }; // world draws streamed; detached entities destroyed as destroy mode would
		LIMEN_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// an instance root's regions, its own entity's or above it, kept resident around the scene's controller by a policy
		// config is under "regions", see limen/engine/region/graph.h
		LIMEN_BEHAVIOR_DEFINE_STATE(
			struct {
				limen::stl::string policy = "distance";
				float load = -1.0f; // -1: the policy's own
				float keep = -1.0f;
				float slack = 2.0f;
				float view = 40.0f;
				float cooldown = 0.25f;
				uint32_t budget = 0;
				bool hide = false;
				bool cull = true; // each view leaves out what the world's own visibility says it cannot see, where the renderer takes it (seen)
				bool freeze = false;
				struct {
					limen::stl::string policy = "";
					float load = -1.0f;
					float keep = -1.0f;
				} activity;
				bool evict = false;
				struct {
					limen::stl::string policy = "";
					float load = -1.0f;
					float keep = -1.0f;
				} geometry;
				bool despawn = false;
				struct {
					limen::stl::string policy = "";
					float load = -1.0f;
					float keep = -1.0f;
					uint32_t budget = 1;
					uint32_t nodes = 6;
					float ms = 0.0f;
					Away away = Away::DESTROY;
				} entities;
				Streaming streaming = Streaming::OFF;
				bool stream = false; // `streaming` resolved for this renderer
				struct {
					limen::stl::string policy = "";
					float load = -1.0f;
					float keep = -1.0f;
					bool lod = false;
					float arrival = 4.0f;
				} world;
				struct {
					bool draw = false;
					bool log = false;
				} debug;
			} settings;

			limen::region::RootRegions regions;
			// its regions' boxes (each part of one) as the renderer takes them (limen::renderer::ViewSeen), another version each time they are made, and each
			// one's region
			struct { uint64_t version = 0; limen::stl::vector<pod::Vector3f> lo, hi; limen::stl::vector<limen::region::Id> region; } boxes;
			limen::region::Streamer streamer; // the draws'
			limen::region::Streamer activity;
			limen::region::Streamer geometry;
			limen::region::Streamer worldStreamer;
			limen::region::Map drawMap;
			limen::stl::vector<limen::stl::vector<limen::region::Id>> drawRooms;
			limen::stl::vector<limen::stl::vector<uint32_t>> roomDraws; // each region's draws: drawRooms the other way
			limen::stl::vector<int8_t> drawLevels;
			// rings nest: what moves is frozen while the ground under it is not in (its region's world draws, a graph's static body still to be made),
			// and thawed once it is; these uids are the ones frozen for it
			limen::stl::unordered_set<size_t> grounding;
			struct {
				size_t resident = SIZE_MAX; // draws in memory at the last look: a change looks again at once
				bool pending = false; // a graph's mesh body still to be made: looked at every tick until there is none
				double next = 0.0, retry = 0.0; // the next look for what moved; regions looked for again
			} ground;
			size_t drawCount = 0;
			bool warnedStream = false;
			size_t orphans = 0; // draws in no room
			limen::region::Streamer entityStreamer;
			limen::stl::vector<uint8_t> removed;
			// by node key, limen::graph::keyOf: a despawned entity's record until it respawns, then waiting to be applied
			limen::stl::unordered_map<uint64_t, limen::stl::vector<uint8_t>> records;
			struct Waiting {
				limen::stl::vector<uint8_t> bytes;
				double since = 0.0;
			};
			limen::stl::unordered_map<uint64_t, Waiting> waiting;
			// topmost detached entities by uid; owned here and queued with this one, since the GC frees only what is queued
			limen::stl::unordered_set<size_t> detached;
			limen::stl::vector<std::pair<limen::region::Id, size_t>> bringing;
			struct {
				size_t taken = 0, brought = 0, refused = 0; // regions
				double worst = 0.0, total = 0.0;
				double worstNode = 0.0;
				limen::stl::string worstName;
				size_t respawned = 0; // nodes
			} entityStats;
			size_t holdUid = 0;
			double holdSince = 0.0;
			pod::Vector3f lastAt = {};
			bool holdGaveUp = false;
			limen::stl::unordered_set<int32_t> evictRetry;
			size_t root = 0; // the instance root's uid
			std::weak_ptr<bool> instance; // its Instance::lifetime as built: another is a reload's, every entity made anew
			size_t nodes = 0;
			bool built = false;
			bool pending = false;
			double checkTime = 0.0;
			limen::region::Id viewer = limen::region::NONE;
			struct {
				size_t loads = 0;
				size_t unloads = 0;
			} stats;

			static const limen::property::Table& properties();
		);
		// derived state, once its description is read
		void LIMEN_API loaded( State& );
		// entity streaming for one region, `regions despawn|spawn <key>`; despawn per `regions.entities.away`:
		// 1 taken, 2 one entity cannot be released so all stay, 0 nothing to take; spawn returns how many nodes' entities are back
		uint8_t LIMEN_API despawn( limen::Object& self, limen::region::Id );
		size_t LIMEN_API spawn( limen::Object& self, limen::region::Id );
		// rings nest: what moves is frozen while the ground under it is not in, thawed once it is; each tick while the world streams
		void LIMEN_API settle( limen::Object& self );
		// what each eye of a scene's view may see of its regions by their own visibility (a BSP's PVS): the camera's from `eye`, each view through portals'
		// from the corners of the opening it comes out of (Source's AddToVisAsExitPortal); none while it has no regions or `regions.cull` is off
		void LIMEN_API seen( limen::Object& self, const pod::Vector3f& eye, const limen::renderer::ViewPortals& portals, limen::renderer::ViewSeen& out );
		// the instance whose regions it keeps, NULL while it has none
		limen::Object* LIMEN_API rootOf( limen::Object& self );
		// a save's record of a node of its root (limen::save): the one it holds (waiting for the node's scripts, or kept while its region is away, with what
		// was sent to it meanwhile), else its entity's as it is, in or detached; PRISTINE for none
		limen::record::Capture LIMEN_API recordOf( limen::Object& self, int32_t node );
		// a loaded save's record for a node of its root that is away or detached, kept for its return; false when it is in (the save gives it)
		bool LIMEN_API keep( limen::Object& self, int32_t node, const limen::stl::vector<uint8_t>& bytes );
	}
}
namespace limen {
	namespace property {
		// true, false, or "auto"
		template<> struct CodecOf<limen::WorldRegionBehavior::Streaming> {
			using T = limen::WorldRegionBehavior::Streaming;
			static Codec make() { Codec c = { Kind::OTHER, "bool or auto",
				[]( const Codec&, void* f, const ext::json::Value& j ) {
					if ( j.is_string() ) { if ( j.get<limen::stl::string>() != "auto" ) return false; *(T*) f = T::AUTO; return true; }
					if ( !j.is_boolean() && !j.is_number() ) return false;
					*(T*) f = ( j.is_boolean() ? j.get<bool>() : j.get<double>() != 0 ) ? T::ON : T::OFF;
					return true;
				},
				[]( const Codec&, const void* f, ext::json::Value& j ) { const T v = *(const T*) f; if ( v == T::AUTO ) j = "auto"; else j = v == T::ON; },
				[]( const Codec&, const void* a, const void* b ) { return *(const T*) a == *(const T*) b; }, nullptr, &packed<T>, &unpacked<T> };
				c.shapes = []( const Codec&, const void* f ) -> size_t { return *(const T*) f == T::AUTO ? shape::STRING : shape::BOOL; };
				return c; }
		};
	}
}
