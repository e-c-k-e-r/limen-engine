#include <limen/engine/graph/graph.h>
#include <limen/utils/math/physics.h>
#include <limen/utils/math/hash.h>
#include <limen/utils/debug/profile.h>
#include <limen/utils/thread/thread.h>
#include <limen/utils/string/base64.h>
#include <limen/utils/memory/map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/memory/memcpy.h>
#include <limen/ext/xatlas/xatlas.h>
#include <limen/utils/math/physics/broadphase/bvh.h>

#include <limen/engine/ext.h>

#if LIMEN_ENV_DREAMCAST
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...) LIMEN_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...) LIMEN_TIMER_MULTITRACE(__VA_ARGS__)
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...) LIMEN_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define LIMEN_DEBUG_TIMER_MULTITRACE_START(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE(...)
	#define LIMEN_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include "graph_internal.h"

namespace graphdetail {
	int32_t placeAmongKind( limen::graph::Resources& resources, const limen::stl::string& image ) {
		auto found = resources.images.indices.find( image );
		if ( found == resources.images.indices.end() ) return -1;
		const auto kind = resources.images.map[image].kind;
		if ( kind != limen::renderer::TextureKind::FLAT && kind != limen::renderer::TextureKind::CUBE ) return -1;
		int32_t place = 0;
		for ( size_t i = 0; i < found->second; ++i ) if ( resources.images.map[resources.images.keys[i]].kind == kind ) ++place;
		return place;
	}
	size_t imageSlots( limen::graph::Resources& resources, limen::renderer::TextureKind kind ) {
		size_t slots = 0;
		for ( auto& key : resources.images.keys ) if ( resources.images.map[key].kind == kind ) ++slots;
		return slots;
	}
	pod::ImageTexture& putImage( limen::graph::Resources& resources, const limen::stl::string& name, limen::renderer::TextureKind kind ) {
		auto& images = resources.images;
		for ( size_t i = images.holes.size(); i-- > 0; ) {
			const size_t at = images.holes[i];
			if ( images.map[images.keys[at]].kind != kind ) continue;
			auto& image = images.place( at, name );
			image.kind = kind;
			return image;
		}
		auto& image = images[name];
		image.kind = kind;
		return image;
	}
}
