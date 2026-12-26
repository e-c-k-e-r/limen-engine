#pragma once

#include <limen/config.h>
#include "./allocator.h"
#include "./string.h"
#include "./vector.h"
#include "./unordered_map.h"

#include <map>
#include <string>

namespace limen {
	namespace stl {
		// map that keeps insertion order and the place of each key, which the GPU is told. Erasing leaves a hole
		template<typename T, typename Key = limen::stl::string>
		struct KeyMap {
		public:
			limen::stl::vector<Key> keys;
			limen::stl::unordered_map<Key, T> map;
			limen::stl::unordered_map<Key, size_t> indices;
			limen::stl::vector<size_t> holes;
			limen::stl::vector<uint32_t> shares;
			uint32_t revision = 0;
			// off for maps whose keys are their places (object 7 is at place 7)
			bool reuse = true;

			KeyMap() = default;
			explicit KeyMap( bool reuse ) : reuse( reuse ) {}

			T& operator[]( const Key& key );
			const T& operator[]( const Key& key ) const;
			
			void reserve( size_t i );
			size_t id( const Key& );
			limen::stl::vector<T> flatten() const;
			limen::stl::vector<T> flattenByIndex() const;
			void clear();
			// what `other` holds added, a key both hold shared; `keep`: the one this holds stays (another read of it in its own order: a model's mesh
			// another graph uploaded already), else it is `other`'s; the keys it kept into `kept` if given
			void merge( KeyMap<T, Key>&& other, bool keep = false, limen::stl::vector<Key>* kept = NULL );
			void import( const KeyMap<T, Key>& other );

			// takes a key out leaving `placeholder` at its place, false if no such key
			bool erase( const Key& key, T placeholder = T{} );
			bool isHole( size_t place ) const;
			size_t live() const { return keys.size() - holes.size(); } // the keys that are not holes
			// The place that a new key is put at next: the last hole, or the one after the last key
			size_t claim() const { return holes.empty() ? keys.size() : holes.back(); }
			// puts a key at a hole or after the last key, whether `reuse` is on or not
			T& place( size_t at, const Key& key );
			// another put in the same key (a model loaded twice) shares it: `share` adds a holder, `unshare` drops one and returns true when none is left
			// the key isn't erased, see `erase`
			void share( const Key& key );
			bool unshare( const Key& key );

		private:
			static constexpr char HOLE = '\x01';
			static Key holeKey( size_t at );
		};
	}
}


template<typename T, typename Key>
T& limen::stl::KeyMap<T,Key>::operator[]( const Key& key ) {
	if ( map.count( key ) == 0 ) return place( reuse ? claim() : keys.size(), key );
	return map[key];
}

template<typename T, typename Key>
const T& limen::stl::KeyMap<T,Key>::operator[]( const Key& key ) const {
	LIMEN_ASSERT( map.count( key ) > 0 );
	return map.at(key);
}

template<typename T, typename Key>
void limen::stl::KeyMap<T,Key>::reserve( size_t i ) {
	keys.reserve(i);
	indices.reserve(i);
	map.reserve(i);
}

template<typename T, typename Key>
size_t limen::stl::KeyMap<T,Key>::id( const Key& key ) {
	if ( indices.count( key ) > 0 ) return indices[key];
	
	const size_t at = reuse ? claim() : keys.size();
	place( at, key );
	return at;
}

template<typename T, typename Key>
void limen::stl::KeyMap<T,Key>::clear() {
	++revision;
	keys.clear();
	holes.clear();
	shares.clear();
	indices.clear();
	map.clear();
}

template<typename T, typename Key>
limen::stl::vector<T> limen::stl::KeyMap<T,Key>::flatten() const {
	limen::stl::vector<T> res; res.reserve(keys.size());
	for ( auto& key : keys ) {
		if ( map.count( key ) == 0 ) {
		//	LIMEN_EXCEPTION("key not in map: {}", key);
			res.emplace_back();
		} else {
			res.emplace_back(map.at(key));
		}
	}
	return res;
}

template<typename T, typename Key>
limen::stl::vector<T> limen::stl::KeyMap<T,Key>::flattenByIndex() const {
	vector<T> res(indices.size());

	for (auto& [key, index] : indices) {
		res[index] = map.at(key);
	}

	return res;
}

template<typename T, typename Key>
void limen::stl::KeyMap<T,Key>::merge( KeyMap<T, Key>&& other, bool keep, limen::stl::vector<Key>* kept ) {
	++revision;
	this->reserve( this->keys.size() + other.live() );

	for ( size_t i = 0; i < other.keys.size(); ++i ) {
		if ( other.isHole( i ) ) continue;
		auto& key = other.keys[i];
		T&& value = std::move(other.map.at(key));

		const bool had = this->map.count(key) != 0;
		if ( !had ) this->place( this->reuse ? this->claim() : this->keys.size(), key );

		if ( had && keep ) { if ( kept ) kept->emplace_back( key ); }
		else this->map[key] = std::move(value);
		if ( had ) this->share( key );
	}

	other.clear();
}

template<typename T, typename Key>
void limen::stl::KeyMap<T,Key>::import( const KeyMap<T, Key>& other ) {
	this->reserve( this->keys.size() + other.live() );

	for ( size_t i = 0; i < other.keys.size(); ++i ) {
		if ( other.isHole( i ) ) continue;
		const bool had = this->map.count( other.keys[i] ) != 0;
		(*this)[other.keys[i]] = other.map.at( other.keys[i] );
		if ( had ) this->share( other.keys[i] );
	}
}

template<typename T, typename Key>
Key limen::stl::KeyMap<T,Key>::holeKey( size_t at ) {
	Key key;
	key.push_back( HOLE );
	for ( char digit : std::to_string( at ) ) key.push_back( digit );
	return key;
}

template<typename T, typename Key>
bool limen::stl::KeyMap<T,Key>::isHole( size_t at ) const {
	return at < keys.size() && !keys[at].empty() && keys[at][0] == HOLE;
}

template<typename T, typename Key>
bool limen::stl::KeyMap<T,Key>::erase( const Key& key, T placeholder ) {
	const Key name = key;
	if ( !name.empty() && name[0] == HOLE ) return false;
	auto found = indices.find( name );
	if ( found == indices.end() ) return false;
	const size_t at = found->second;

	++revision;
	map.erase( name );
	indices.erase( found );
	const Key hole = holeKey( at );
	keys[at] = hole;
	map[hole] = std::move( placeholder );
	indices[hole] = at;
	holes.push_back( at );
	if ( at < shares.size() ) shares[at] = 0;
	return true;
}

template<typename T, typename Key>
T& limen::stl::KeyMap<T,Key>::place( size_t at, const Key& key ) {
	LIMEN_ASSERT( at <= keys.size() && ( at == keys.size() || isHole( at ) ) );
	LIMEN_ASSERT( map.count( key ) == 0 );
	++revision;
	if ( at == keys.size() ) {
		keys.emplace_back( key );
	} else {
		const Key hole = keys[at];
		map.erase( hole );
		indices.erase( hole );
		for ( size_t i = holes.size(); i-- > 0; ) if ( holes[i] == at ) { holes.erase( holes.begin() + i ); break; }
		keys[at] = key;
	}
	indices[key] = at;
	if ( at < shares.size() ) shares[at] = 0;
	return map[key];
}

template<typename T, typename Key>
void limen::stl::KeyMap<T,Key>::share( const Key& key ) {
	auto found = indices.find( key );
	if ( found == indices.end() ) return;
	if ( shares.size() < keys.size() ) shares.resize( keys.size(), 0 );
	uint32_t& count = shares[found->second];
	count = count ? count + 1 : 2;
}

template<typename T, typename Key>
bool limen::stl::KeyMap<T,Key>::unshare( const Key& key ) {
	auto found = indices.find( key );
	if ( found == indices.end() ) return false;
	const size_t at = found->second;
	if ( at < shares.size() && shares[at] > 1 ) {
		if ( --shares[at] == 1 ) shares[at] = 0;
		return false;
	}
	return true;
}
