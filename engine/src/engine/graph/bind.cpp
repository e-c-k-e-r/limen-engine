#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include "graph_internal.h"

namespace graphdetail {
	int32_t placeAmongKind( pod::Graph::Storage& storage, const uf::stl::string& image ) {
		auto found = storage.images.indices.find( image );
		if ( found == storage.images.indices.end() ) return -1;
		const auto kind = storage.images.map[image].kind;
		if ( kind != uf::renderer::TextureKind::FLAT && kind != uf::renderer::TextureKind::CUBE ) return -1;
		int32_t place = 0;
		for ( size_t i = 0; i < found->second; ++i ) if ( storage.images.map[storage.images.keys[i]].kind == kind ) ++place;
		return place;
	}
	size_t imageSlots( pod::Graph::Storage& storage, uf::renderer::TextureKind kind ) {
		size_t slots = 0;
		for ( auto& key : storage.images.keys ) if ( storage.images.map[key].kind == kind ) ++slots;
		return slots;
	}
	pod::ImageTexture& putImage( pod::Graph::Storage& storage, const uf::stl::string& name, uf::renderer::TextureKind kind ) {
		auto& images = storage.images;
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
