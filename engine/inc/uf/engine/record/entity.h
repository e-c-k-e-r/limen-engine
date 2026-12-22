#pragma once

// an entity's record as bytes, see uf/engine/record/record.h: what differs from its map, its place and motion, its scripts' and behaviors' state, its
// scripts' declared properties, its hook queue, and the entities those refer to by persistent ID. `capture` classifies it as one of three kinds

#include <uf/engine/record/record.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/string/hash.h>

namespace uf {
	namespace record {
		enum class Kind : uint8_t { PRISTINE, DIRTY, COMPLEX };

		struct Capture {
			Kind kind = Kind::COMPLEX;
			uf::stl::string why; // what makes it complex
			uf::stl::vector<uint8_t> bytes; // the record, when dirty
		};

		// what a behavior with state hands the pack/unpack hooks: sections by behavior metadata id
		struct Payload {
			Writer* writer = NULL;
			uf::stl::vector<std::pair<uint32_t, Reader>> sections;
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
		#if UF_CTTI
			return type.hash();
		#else
			return type.hash_code();
		#endif
		}
		void UF_API allow( TYPE_HASH_T type );
		void UF_API disallow( TYPE_HASH_T type ); // undoes allow, for tests
		bool UF_API allowed( TYPE_HASH_T type );
		// a behavior's section id: its metadata type's hash in 32 bits
		uint32_t UF_API sectionOf( TYPE_HASH_T type );
		// the same id from a state type's CTTI name: the behavior's name (its namespace's last segment), not the state type's,
		// so renaming the state type leaves a record's sections where they are
		inline uint32_t sectionOfName( const uf::stl::string& typeName ) {
			uf::stl::string full = typeName;
			constexpr uf::stl::string_view WITH = "[with T = ";
			if ( full.starts_with( WITH ) ) full.erase( 0, WITH.size() );
			if ( full.ends_with( "]" ) ) full.pop_back();
			const auto behavior = uf::string::namespaceGetLast( uf::string::namespaceRemoveLast( full ) );
			return sectionOf( (TYPE_HASH_T) uf::hashed_string( behavior ) );
		}

		// what differs from `baseline` and rest; doesn't change the entity
		Capture UF_API capture( uf::Object& entity, const pod::Transform<>& baseline );
		// one the game spawns (the player): placed by nothing, so where it is is always said; what its scripts or behaviors hold beyond what they say is left
		// out rather than making it complex
		Capture UF_API captureSpawned( uf::Object& entity );
		// the root's instance tables, rig and draw and light defaults, that differ from how it was built, as properties only; pristine if none
		// a scene's behaviors hold what a record cannot
		Capture UF_API captureRoot( uf::Object& root );
		// roots of instances that are a whole file, the scene or a file its parent lists, by ID, once each: those no node record or placed `#` record
		// covers; not persistent ones or the player's
		uf::stl::vector<std::pair<uf::stl::string, uf::Object*>> UF_API rootsOf( uf::Object& scene );
		// the properties a record keeps: those changed since it was built
		uf::stl::vector<uf::stl::string> UF_API changedOf( uf::Object& entity );
		// a record of an entity the game removed, killed or broken: it is not respawned
		uf::stl::vector<uint8_t> UF_API gone();
		bool UF_API isGone( const uf::stl::vector<uint8_t>& bytes );
		// IDs of placed entities the game removed from a scene, held by the scene, a node's by its graph until uf::graph::release, written in saves
		// `taken`: as one goes, from uf::Object::queueDeletion; `unmark`: the editor removed it, saved by its file, or it was respawned
		struct Gone { uf::stl::unordered_set<uf::stl::string> ids; };
		// the scene's player or anything under it: the game's spawn, not placed by the scene's files, so never recorded
		bool UF_API ofPlayer( uf::Entity& entity );
		void UF_API taken( uf::Object& entity );
		void UF_API mark( uf::Entity& scene, const uf::stl::string& id );
		void UF_API unmark( uf::Entity& scene, const uf::stl::string& id );
		const uf::stl::unordered_set<uf::stl::string>& UF_API goneOf( uf::Entity& scene );
		bool UF_API apply( uf::Object& entity, const uf::stl::vector<uint8_t>& bytes );
		bool UF_API ready( uf::Object& entity );
		// hands the record's state back to the scripts and behaviors, its references resolved by ID, and its hook queue queued again (what the entity
		// has queued already is not queued twice); true when it had none for them or they took it
		bool UF_API settle( uf::Object& entity, const uf::stl::vector<uint8_t>& bytes );
		// the persistent IDs of the entities a record refers to: it is given once they are in
		uf::stl::vector<uf::stl::string> UF_API referencesOf( const uf::stl::vector<uint8_t>& bytes );
		// a record with one more section, or only that section if empty: mail held for an absent entity
		uf::stl::vector<uint8_t> UF_API withSection( const uf::stl::vector<uint8_t>& bytes, uint32_t id, const uf::stl::vector<uint8_t>& section );
	}
}

// what `pack` and `unpack` in a behavior's metadata bind in `initialize`
#define UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( METADATA ) {\
	const uint32_t section = uf::record::sectionOfName( TYPE_NAME( TYPE_SANITIZE( decltype(METADATA) ) ) );\
	uf::record::allow( TYPE_HASH( decltype(METADATA) ) );\
	this->addHook( "record:Pack.%UID%", [&, section]( uf::record::Payload& payload ){ payload.write( section, [&]( uf::record::Writer& writer ){ METADATA.pack( self, writer ); } ); });\
	this->addHook( "record:Unpack.%UID%", [&, section]( uf::record::Payload& payload ){ payload.read( section, [&]( uf::record::Reader& reader ){ METADATA.unpack( self, reader ); } ); });\
}
