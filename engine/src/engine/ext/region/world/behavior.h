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

namespace ext {
	namespace WorldRegionBehavior {
		// `regions.stream` as it is said: true, false, or "auto" (where the renderer streams, uf::renderer::caps().streams: the Dreamcast, GL)
		enum class Streaming : uint8_t { OFF, ON, AUTO };
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { STREAM = 1 }; // whether its world's draws are streamed
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// regions a graph says it has, kept resident about the scene's controller by a policy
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
				} entities;
				Streaming streaming = Streaming::OFF;
				bool stream = false; // (what its streaming is, of this renderer)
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

			uf::region::GraphRegions regions;
			uf::region::Streamer streamer; // the draws'
			uf::region::Streamer activity;
			uf::region::Streamer geometry;
			uf::region::Streamer worldStreamer;
			uf::region::Map drawMap;
			uf::stl::vector<uf::stl::vector<uf::region::Id>> drawRooms;
			uf::stl::vector<int8_t> drawLevels;
			size_t drawCount = 0;
			bool warnedStream = false;
			size_t orphans = 0; // how many of them no room has any of
			uf::region::Streamer entityStreamer;
			uf::stl::vector<uint8_t> removed;
			// by node key (uf::graph::keyOf): what an entity taken out held, kept until it is made again, then waiting to be given to it
			uf::stl::unordered_map<uint64_t, uf::stl::vector<uint8_t>> records;
			struct Waiting {
				uf::stl::vector<uint8_t> bytes;
				double since = 0.0;
			};
			uf::stl::unordered_map<uint64_t, Waiting> waiting;
			uf::stl::vector<std::pair<uf::region::Id, size_t>> bringing;
			struct {
				size_t taken = 0, brought = 0, refused = 0; // regions
				size_t kept = 0, bytes = 0; // records, and what they are
				double worst = 0.0, total = 0.0;
				double worstNode = 0.0;
				uf::stl::string worstName; // and which
				size_t made = 0; // nodes made again
			} entityStats;
			size_t holdUid = 0;
			double holdSince = 0.0;
			pod::Vector3f lastAt = {};
			bool holdGaveUp = false;
			uf::stl::unordered_set<int32_t> evictRetry;
			size_t host = 0;
			size_t nodes = 0;
			bool built = false;
			bool pending = false;
			double checkTime = 0.0;
			uf::region::Id viewer = uf::region::NONE;
			struct {
				size_t loads = 0;
				size_t unloads = 0;
			} stats;

			void loaded(); // what its values make of it once they are read (its description's, as it is made)
			static const uf::property::Table& properties();
		);
	}
}
namespace uf {
	namespace property {
		// true, false, or "auto"
		template<> struct CodecOf<ext::WorldRegionBehavior::Streaming> {
			using T = ext::WorldRegionBehavior::Streaming;
			static Codec make() { return { Kind::OTHER, "bool or auto",
				[]( void* f, const ext::json::Value& j ) {
					if ( j.is_string() ) { if ( j.get<uf::stl::string>() != "auto" ) return false; *(T*) f = T::AUTO; return true; }
					if ( !j.is_boolean() && !j.is_number() ) return false;
					*(T*) f = ( j.is_boolean() ? j.get<bool>() : j.get<double>() != 0 ) ? T::ON : T::OFF;
					return true;
				},
				[]( const void* f, ext::json::Value& j ) { const T v = *(const T*) f; if ( v == T::AUTO ) j = "auto"; else j = v == T::ON; },
				[]( const void* a, const void* b ) { return *(const T*) a == *(const T*) b; }, nullptr, &packed<T>, &unpacked<T> }; }
		};
	}
}
