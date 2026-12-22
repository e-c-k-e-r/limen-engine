#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/region/graph.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/engine/property/property.h>
#include <uf/engine/record/entity.h>

namespace ext {
	namespace WorldRegionBehavior {
		// `regions.stream`: true, false, or "auto", which streams where uf::renderer::caps().streams: the Dreamcast, GL
		enum class Streaming : uint8_t { OFF, ON, AUTO };
		// `regions.entities.away`: destroy records what differs from their description and respawns them on return;
		// detach keeps them alive out of the scene and puts them back as they were, trading memory for no respawn
		enum class Away : uint8_t { DESTROY, DETACH };
		// property change effects
		enum Changes : uint32_t { STREAM = 1, AWAY = 2 }; // world draws streamed; detached entities destroyed as destroy mode would
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// an instance root's regions, its own entity's or above it, kept resident around the scene's controller by a policy
		// config is under "regions", see uf/engine/region/graph.h
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				uf::stl::string policy = "distance";
				float load = -1.0f; // -1: the policy's own
				float keep = -1.0f;
				float slack = 2.0f;
				float view = 40.0f;
				float cooldown = 0.25f;
				uint32_t budget = 0;
				bool hide = false;
				bool freeze = false;
				struct {
					uf::stl::string policy = "";
					float load = -1.0f;
					float keep = -1.0f;
				} activity;
				bool evict = false;
				struct {
					uf::stl::string policy = "";
					float load = -1.0f;
					float keep = -1.0f;
				} geometry;
				bool despawn = false;
				struct {
					uf::stl::string policy = "";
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
					uf::stl::string policy = "";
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

			uf::region::RootRegions regions;
			uf::region::Streamer streamer; // the draws'
			uf::region::Streamer activity;
			uf::region::Streamer geometry;
			uf::region::Streamer worldStreamer;
			uf::region::Map drawMap;
			uf::stl::vector<uf::stl::vector<uf::region::Id>> drawRooms;
			uf::stl::vector<uf::stl::vector<uint32_t>> roomDraws; // each region's draws: drawRooms the other way
			uf::stl::vector<int8_t> drawLevels;
			// rings nest: what moves is frozen while the ground under it is not in (its region's world draws, a graph's static body still to be made),
			// and thawed once it is; these uids are the ones frozen for it
			uf::stl::unordered_set<size_t> grounding;
			struct {
				size_t resident = SIZE_MAX; // draws in memory at the last look: a change looks again at once
				bool pending = false; // a graph's mesh body still to be made: looked at every tick until there is none
				double next = 0.0, retry = 0.0; // the next look for what moved; regions looked for again
			} ground;
			size_t drawCount = 0;
			bool warnedStream = false;
			size_t orphans = 0; // draws in no room
			uf::region::Streamer entityStreamer;
			uf::stl::vector<uint8_t> removed;
			// by node key, uf::graph::keyOf: a despawned entity's record until it respawns, then waiting to be applied
			uf::stl::unordered_map<uint64_t, uf::stl::vector<uint8_t>> records;
			struct Waiting {
				uf::stl::vector<uint8_t> bytes;
				double since = 0.0;
			};
			uf::stl::unordered_map<uint64_t, Waiting> waiting;
			// topmost detached entities by uid; owned here and queued with this one, since the GC frees only what is queued
			uf::stl::unordered_set<size_t> detached;
			uf::stl::vector<std::pair<uf::region::Id, size_t>> bringing;
			struct {
				size_t taken = 0, brought = 0, refused = 0; // regions
				double worst = 0.0, total = 0.0;
				double worstNode = 0.0;
				uf::stl::string worstName;
				size_t respawned = 0; // nodes
			} entityStats;
			size_t holdUid = 0;
			double holdSince = 0.0;
			pod::Vector3f lastAt = {};
			bool holdGaveUp = false;
			uf::stl::unordered_set<int32_t> evictRetry;
			size_t root = 0; // the instance root's uid
			std::weak_ptr<bool> instance; // its Instance::lifetime as built: another is a reload's, every entity made anew
			size_t nodes = 0;
			bool built = false;
			bool pending = false;
			double checkTime = 0.0;
			uf::region::Id viewer = uf::region::NONE;
			struct {
				size_t loads = 0;
				size_t unloads = 0;
			} stats;

			static const uf::property::Table& properties();
		);
		// derived state, once its description is read
		void UF_API loaded( Metadata& );
		// entity streaming for one region, `regions despawn|spawn <key>`; despawn per `regions.entities.away`:
		// 1 taken, 2 one entity cannot be released so all stay, 0 nothing to take; spawn returns how many nodes' entities are back
		uint8_t UF_API despawn( uf::Object& self, uf::region::Id );
		size_t UF_API spawn( uf::Object& self, uf::region::Id );
		// rings nest: what moves is frozen while the ground under it is not in, thawed once it is; each tick while the world streams
		void UF_API settle( uf::Object& self );
		// the instance whose regions it keeps, NULL while it has none
		uf::Object* UF_API rootOf( uf::Object& self );
		// a save's record of a node of its root (uf::save): the one it holds (waiting for the node's scripts, or kept while its region is away, with what
		// was sent to it meanwhile), else its entity's as it is, in or detached; PRISTINE for none
		uf::record::Capture UF_API recordOf( uf::Object& self, int32_t node );
		// a loaded save's record for a node of its root that is away or detached, kept for its return; false when it is in (the save gives it)
		bool UF_API keep( uf::Object& self, int32_t node, const uf::stl::vector<uint8_t>& bytes );
	}
}
namespace uf {
	namespace property {
		// true, false, or "auto"
		template<> struct CodecOf<ext::WorldRegionBehavior::Streaming> {
			using T = ext::WorldRegionBehavior::Streaming;
			static Codec make() { Codec c = { Kind::OTHER, "bool or auto",
				[]( void* f, const ext::json::Value& j ) {
					if ( j.is_string() ) { if ( j.get<uf::stl::string>() != "auto" ) return false; *(T*) f = T::AUTO; return true; }
					if ( !j.is_boolean() && !j.is_number() ) return false;
					*(T*) f = ( j.is_boolean() ? j.get<bool>() : j.get<double>() != 0 ) ? T::ON : T::OFF;
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const T v = *(const T*) f; if ( v == T::AUTO ) j = "auto"; else j = v == T::ON; },
				[]( const void* a, const void* b ) { return *(const T*) a == *(const T*) b; }, nullptr, &packed<T>, &unpacked<T> };
				c.shape = []( const void* f ) -> size_t { return *(const T*) f == T::AUTO ? shape::STRING : shape::BOOL; };
				return c; }
		};
	}
}
