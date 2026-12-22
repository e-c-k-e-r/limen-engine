#pragma once

// what of an entity differs from its map, for a region that unloads it

#include <uf/config.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/reader.h>
#include <uf/utils/memory/writer.h>

#include <cstdint>

namespace uf {
	namespace record {
		// the entities a record refers to, by persistent ID (uf::description::idOf), a value naming one by its place in the list: a uid means nothing
		// after a load. A writer's collects them, a reader's holds each one's uid as it is now (0 while it is not in)
		struct References {
			uf::stl::vector<uf::stl::string> ids;
			uf::stl::vector<size_t> uids;
			uf::stl::string unsaid; // why one could not be written: an entity with no persistent ID
		};

		// the engine's binary stream (uf/utils/memory/writer.h, reader.h), and what a record packs beyond plain values
		class UF_API Writer : public uf::stl::writer {
		public:
			using uf::stl::writer::writer;
			References* references = nullptr;

			void vec3( const pod::Vector3f& value ); // three floats, as they are
			// orientation in 6 bytes: drop the largest component, 15 bits for each of the other three
			void quat( const pod::Quaternion<float>& value );
			// an entity by its uid, as its place in the references (0 none, or gone); one with no persistent ID, or with no references to go in, is
			// written as none and said in `unsaid`
			void entity( size_t uid );
		};

		class UF_API Reader : public uf::stl::reader {
		public:
			using uf::stl::reader::reader;
			Reader() = default;
			Reader( const uf::stl::reader& from, const References* references = nullptr ) : uf::stl::reader( from ), references( references ) {}
			const References* references = nullptr;

			pod::Vector3f vec3();
			pod::Quaternion<float> quat();
			// what `entity` wrote: the uid of that entity now, 0 for none or one not in
			size_t entity();
			Reader window( size_t length ) { return Reader( uf::stl::reader::window( length ), references ); }
		};
	}
}
