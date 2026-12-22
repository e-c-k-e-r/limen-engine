#pragma once

// what of an entity differs from its map, for a region that unloads it

#include <limen/config.h>
#include <limen/utils/math/vector.h>
#include <limen/utils/math/quaternion.h>
#include <limen/utils/memory/string.h>
#include <limen/utils/memory/vector.h>
#include <limen/utils/memory/reader.h>
#include <limen/utils/memory/writer.h>

#include <cstdint>

namespace limen {
	namespace record {
		// the entities a record refers to, by persistent ID (limen::description::idOf), a value naming one by its place in the list: a uid means nothing
		// after a load. A writer's collects them, a reader's holds each one's uid as it is now (0 while it is not in)
		struct References {
			limen::stl::vector<limen::stl::string> ids;
			limen::stl::vector<size_t> uids;
			limen::stl::string unsaid; // why one could not be written: an entity with no persistent ID
		};

		// the engine's binary stream (limen/utils/memory/writer.h, reader.h), and what a record packs beyond plain values
		class LIMEN_API Writer : public limen::stl::writer {
		public:
			using limen::stl::writer::writer;
			References* references = nullptr;

			void vec3( const pod::Vector3f& value ); // three floats, as they are
			// orientation in 6 bytes: drop the largest component, 15 bits for each of the other three
			void quat( const pod::Quaternion<float>& value );
			// an entity by its uid, as its place in the references (0 none, or gone); one with no persistent ID, or with no references to go in, is
			// written as none and said in `unsaid`
			void entity( size_t uid );
		};

		class LIMEN_API Reader : public limen::stl::reader {
		public:
			using limen::stl::reader::reader;
			Reader() = default;
			Reader( const limen::stl::reader& from, const References* references = nullptr ) : limen::stl::reader( from ), references( references ) {}
			const References* references = nullptr;

			pod::Vector3f vec3();
			pod::Quaternion<float> quat();
			// what `entity` wrote: the uid of that entity now, 0 for none or one not in
			size_t entity();
			Reader window( size_t length ) { return Reader( limen::stl::reader::window( length ), references ); }
		};
	}
}
