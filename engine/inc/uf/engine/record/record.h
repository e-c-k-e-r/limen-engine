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
		// the engine's binary stream (uf/utils/memory/writer.h, reader.h), and what a record packs beyond plain values
		class UF_API Writer : public uf::stl::writer {
		public:
			using uf::stl::writer::writer;
			void vec3( const pod::Vector3f& value ); // three floats, as they are
			// orientation in 6 bytes: drop the largest component, 15 bits for each of the other three
			void quat( const pod::Quaternion<float>& value );
		};

		class UF_API Reader : public uf::stl::reader {
		public:
			using uf::stl::reader::reader;
			Reader() = default;
			Reader( const uf::stl::reader& from ) : uf::stl::reader( from ) {}

			pod::Vector3f vec3();
			pod::Quaternion<float> quat();
			Reader window( size_t length ) { return Reader( uf::stl::reader::window( length ) ); }
		};
	}
}
