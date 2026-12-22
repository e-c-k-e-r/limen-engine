#pragma once

#include "vector.h"
#include "string.h"
#include "memcpy.h"

#include <cstdint>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
	#error "limen::stl::writer writes values as their bytes, little-endian: a big-endian target needs them swapped"
#endif

namespace limen {
	namespace stl {
		// writes into a buffer it is given (at `offset`, growing it), or into one of its own when it is given none: values as their bytes, and
		// the variable-length forms (varint, zigzag, length-prefixed strings, quantized numbers); limen::stl::reader reads them back
		// aligned: a value starts at a multiple of its alignment from the buffer's start (what is skipped is zeros when the buffer grows)
		class LIMEN_API writer {
		private:
			limen::stl::vector<uint8_t> m_owned;
			limen::stl::vector<uint8_t>* m_buffer = &m_owned;
			uint32_t m_offset = 0;
			bool m_aligned = false;

			inline void ensure_space( size_t bytes ) {
				if ( m_offset + bytes > m_buffer->size() ) {
					m_buffer->resize( m_offset + bytes );
				}
			}
			inline void align( size_t alignment ) {
				if ( m_aligned ) pad( alignment );
			}
		public:
			writer( bool aligned = false ); // into its own buffer
			writer( limen::stl::vector<uint8_t>& buffer, uint32_t offset = 0, bool aligned = false );
			writer( limen::stl::vector<uint8_t>& buffer, bool aligned );
			// (a copy of one that owns its buffer owns a copy of it)
			writer( const writer& other );
			writer( writer&& other );
			writer& operator=( const writer& other );
			writer& operator=( writer&& other );

			inline uint32_t offset() const { return m_offset; }
			inline void seek( uint32_t offset ) { m_offset = offset; }
			inline void skip( size_t bytes ) {
				m_offset += bytes;
				ensure_space(0);
			}
			// on to the next multiple of `alignment` from the buffer's start, aligned or not
			inline void pad( size_t alignment ) {
				const uint32_t misaligned = m_offset % alignment;
				if ( misaligned != 0 ) skip( alignment - misaligned );
			}

			const limen::stl::vector<uint8_t>& data() const { return *m_buffer; }
			size_t size() const { return m_buffer->size(); }
			void clear() { m_buffer->clear(); m_offset = 0; }

			template<typename T>
			T* reserve( size_t writeSize = sizeof(T) ) {
				align( alignof(T) );
				ensure_space( writeSize );
				T* ptr = reinterpret_cast<T*>( m_buffer->data() + m_offset );
				m_offset += writeSize;
				return ptr;
			}

			template<typename T>
			bool write( const T& value, size_t writeSize = sizeof(T) ) {
				align( alignof(T) );
				ensure_space( writeSize );
				limen::stl::memcpy( m_buffer->data() + m_offset, &value, std::min(sizeof(T), writeSize) );
				m_offset += writeSize;
				return true;
			}

			template<typename T>
			bool write( const T* data, size_t count ) {
				if ( !data || count == 0 ) return false;

				align( alignof(T) );

				size_t bytes = count * sizeof(T);
				ensure_space( bytes );

				limen::stl::memcpy( m_buffer->data() + m_offset, data, bytes );

				m_offset += bytes;
				return true;
			}

			// (without it a pointer that is not const is written as itself, a value: `const T&` binds it without converting it)
			template<typename T>
			bool write( T* data, size_t count ) {
				return write( (const T*) data, count );
			}

			template<typename T>
			bool write( const limen::stl::vector<T>& inArray ) {
				return write( inArray.data(), inArray.size() );
			}

			// by name, as limen::stl::reader reads them
			void u8( uint8_t value ) { write( value ); }
			void u16( uint16_t value ) { write( value ); }
			void u32( uint32_t value ) { write( value ); }
			void u64( uint64_t value ) { write( value ); }
			void f32( float value ) { write( value ); }
			void f64( double value ) { write( value ); }
			// 7 bits a byte, the high bit set on all but the last
			void varint( uint64_t value );
			// a signed number as a varint, small either side of 0 small
			void zigzag( int64_t value );
			// its length as a varint, then its bytes
			void string( const limen::stl::string& value );
			// as they are, never aligned
			void bytes( const void* data, size_t length );
			// a number as a count of steps (0.01 m/s in 1/128 steps is 1 byte)
			void quantized( float value, float step );
		};
	}
}
