#pragma once

#include <limen/config.h>
#include "./allocator.h"

#include <unordered_map>
#include "vector.h"
#include <limen/utils/math/hash.h>

namespace limen {
	namespace stl {
		template<
			class Key,
			class T,
			class Hash = limen::algo::hasher,
			class KeyEqual = std::equal_to<Key>,
		#if LIMEN_MEMORYPOOL_USE_ALLOCATOR
			class Allocator = limen::Allocator<std::pair<const Key, T>>
		#else
			class Allocator = std::allocator<std::pair<const Key, T>>
		#endif
		>
		using unordered_map = std::unordered_map<Key, T, Hash, KeyEqual, Allocator>;

		template<typename Key, typename T>
		limen::stl::vector<Key> keys( const limen::stl::unordered_map<Key, T>& map ) {
			limen::stl::vector<Key> keys; keys.reserve( map.size() );
			for ( auto pair : map ) keys.emplace_back( pair.first );
			return keys;
		}

		template<typename Key, typename T>
		limen::stl::vector<T> values( const limen::stl::unordered_map<Key, T>& map ) {
			limen::stl::vector<T> values; values.reserve( map.size() );
			for ( auto pair : map ) values.emplace_back( pair.second );
			return values;
		}
	}
}