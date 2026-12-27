#pragma once

// an entity's record as bytes, see limen/engine/record/record.h: what differs from its map, its place and motion, its scripts' and behaviors' state, its
// scripts' declared properties, its hook queue, and the entities those refer to by persistent ID. `capture` classifies it as one of three kinds

#include <limen/engine/record/record.h>
#include <limen/engine/object/object.h>
#include <limen/utils/math/transform.h>
#include <limen/utils/memory/unordered_map.h>
#include <limen/utils/memory/unordered_set.h>
#include <limen/utils/string/ext.h>
#include <limen/utils/string/hash.h>

namespace limen {
	namespace record {
		enum class Kind : uint8_t { PRISTINE, DIRTY, COMPLEX };

		struct Capture {
			Kind kind = Kind::COMPLEX;
			limen::stl::string why; // what makes it complex
			limen::stl::vector<uint8_t> bytes; // the record, when dirty
		};

		// what a behavior with state hands the pack/unpack hooks: sections by behavior metadata id
		struct Payload {
			Writer* writer = NULL;
			limen::stl::vector<std::pair<uint32_t, Reader>> sections;
			size_t written = 0;
			bool refused = false;

			template<typename F> void write( uint32_t id, F&& fill ) {
				Writer inner; inner.references = writer->references; fill( inner );
				if ( inner.size() == 0 ) return;
				writer->u32( id ); writer->varint( inner.size() ); writer->bytes( inner.data().data(), inner.size() );
				++written;
			}
			template<typename F> void read( uint32_t id, F&& take ) {
				for ( auto& [ found, reader ] : sections ) if ( found == id ) { Reader copy = reader; take( copy ); return; }
			}
		};

		inline TYPE_HASH_T hashOf( const TYPE_INDEX_T& type ) {
		#if LIMEN_CTTI
			return type.hash();
		#else
			return type.hash_code();
		#endif
		}
		void LIMEN_API allow( TYPE_HASH_T type );
		void LIMEN_API disallow( TYPE_HASH_T type ); // undoes allow, for tests
		bool LIMEN_API allowed( TYPE_HASH_T type );
		// a behavior's section id: its metadata type's hash in 32 bits
		uint32_t LIMEN_API sectionOf( TYPE_HASH_T type );
		// the same id from a state type's CTTI name: the behavior's name (its namespace's last segment), not the state type's,
		// so renaming the state type leaves a record's sections where they are
		inline uint32_t sectionOfName( const limen::stl::string& typeName ) {
			limen::stl::string full = typeName;
			constexpr limen::stl::string_view WITH = "[with T = ";
			if ( full.starts_with( WITH ) ) full.erase( 0, WITH.size() );
			if ( full.ends_with( "]" ) ) full.pop_back();
			const auto behavior = limen::string::namespaceGetLast( limen::string::namespaceRemoveLast( full ) );
			return sectionOf( (TYPE_HASH_T) limen::hashed_string( behavior ) );
		}

		// what differs from `baseline` and rest; doesn't change the entity
		Capture LIMEN_API capture( limen::Object& entity, const pod::Transform<>& baseline );
		// one the game spawns (the player): placed by nothing, so where it is is always said; what its scripts or behaviors hold beyond what they say is left
		// out rather than making it complex
		Capture LIMEN_API captureSpawned( limen::Object& entity );
		// the root's instance tables, rig and draw and light defaults, that differ from how it was built, as properties only; pristine if none
		// a scene's behaviors hold what a record cannot
		Capture LIMEN_API captureRoot( limen::Object& root );
		// roots of instances that are a whole file, the scene or a file its parent lists, by ID, once each: those no node record or placed `#` record
		// covers; not persistent ones or the player's
		limen::stl::vector<std::pair<limen::stl::string, limen::Object*>> LIMEN_API rootsOf( limen::Object& scene );
		// the properties a record keeps: those changed since it was built
		limen::stl::vector<limen::stl::string> LIMEN_API changedOf( limen::Object& entity );
		// a record of an entity the game removed, killed or broken: it is not respawned
		limen::stl::vector<uint8_t> LIMEN_API gone();
		bool LIMEN_API isGone( const limen::stl::vector<uint8_t>& bytes );
		bool LIMEN_API readable( const limen::stl::vector<uint8_t>& bytes ); // of this version of the format
		// IDs of placed entities the game removed from a scene, held by the scene, a node's by its graph until limen::graph::release, written in saves
		// `taken`: as one goes, from limen::Object::queueDeletion; `unmark`: the editor removed it, saved by its file, or it was respawned
		struct Gone { limen::stl::unordered_set<limen::stl::string> ids; };
		// the scene's player or anything under it: the game's spawn, not placed by the scene's files, so never recorded
		bool LIMEN_API ofPlayer( limen::Entity& entity );
		void LIMEN_API taken( limen::Object& entity );
		void LIMEN_API mark( limen::Entity& scene, const limen::stl::string& id );
		void LIMEN_API unmark( limen::Entity& scene, const limen::stl::string& id );
		const limen::stl::unordered_set<limen::stl::string>& LIMEN_API goneOf( limen::Entity& scene );
		bool LIMEN_API apply( limen::Object& entity, const limen::stl::vector<uint8_t>& bytes );
		bool LIMEN_API ready( limen::Object& entity );
		// hands the record's state back to the scripts and behaviors, its references resolved by ID, and its hook queue queued again (what the entity
		// has queued already is not queued twice); true when it had none for them or they took it
		bool LIMEN_API settle( limen::Object& entity, const limen::stl::vector<uint8_t>& bytes );
		// the persistent IDs of the entities a record refers to: it is given once they are in
		limen::stl::vector<limen::stl::string> LIMEN_API referencesOf( const limen::stl::vector<uint8_t>& bytes );
		// a record with one more section, or only that section if empty: mail held for an absent entity
		limen::stl::vector<uint8_t> LIMEN_API withSection( const limen::stl::vector<uint8_t>& bytes, uint32_t id, const limen::stl::vector<uint8_t>& section );
		// a record whose references to some entities are to others, by ID: what it refers to made again elsewhere under new IDs (a level change's)
		limen::stl::vector<uint8_t> LIMEN_API withReferences( const limen::stl::vector<uint8_t>& bytes, const limen::stl::unordered_map<limen::stl::string, limen::stl::string>& to );
	}
}

// what `pack` and `unpack` in a behavior's metadata bind in `initialize`
#define LIMEN_BEHAVIOR_STATE_BIND_RECORD_HOOKS( STATE ) {\
	const uint32_t section = limen::record::sectionOfName( TYPE_NAME( TYPE_SANITIZE( decltype(STATE) ) ) );\
	limen::record::allow( TYPE_HASH( decltype(STATE) ) );\
	this->addHook( "record:Pack.%UID%", [&, section]( limen::record::Payload& payload ){ payload.write( section, [&]( limen::record::Writer& writer ){ STATE.pack( self, writer ); } ); });\
	this->addHook( "record:Unpack.%UID%", [&, section]( limen::record::Payload& payload ){ payload.read( section, [&]( limen::record::Reader& reader ){ STATE.unpack( self, reader ); } ); });\
}
